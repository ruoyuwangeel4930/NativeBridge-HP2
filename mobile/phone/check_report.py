"""Offline regressions for NB_FRAME and overlapping SurfaceFlinger samples."""
import contextlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

import frame_report as report

V76 = ('id,elapsed_us,present_us,reacquire_us,waits_us,cpu_us,draws,first_draw_us,'
       'io_us,io_calls,pace_us,worker_io_us,worker_io_calls,end_ms')
V77 = V76 + (',phase,yield_us,yields,max_yield_us,voluntary_cs,involuntary_cs,'
             'first_draw_cpu_us,pre_present_us,pre_present_cpu_us')
V78 = V77 + (',vb_locks,vb_discards,vb_fallbacks,vb_lock_us,vb_max_lock_us,vb_bytes,'
             'first_draw_core,pre_present_core')


def query(*times):
    """One raw --latency query, with time arguments in ms."""
    return '16666666\n' + ''.join(
        f'{(t-2)*1000000}\t{t*1000000}\t{(t-1)*1000000}\n' for t in times)


def frame(i, end, extra=''):
    return f'{i},16667,2000,2,0,9000,550,-1,0,0,1400,0,0,{end}{extra}\n'


class ReportTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.lat = self.root / 'surface.lat'

    def display(self, text, hz=60):
        self.lat.write_text(text)
        with contextlib.redirect_stdout(io.StringIO()) as out:
            report.display(self.lat, 0, 10000, hz)
        return out.getvalue()

    def test_overlap_and_hole(self):
        first = query(100, 117, 150, 183)
        text = first + first + query(150, 183, 200, 250) + query(2250, 2283, 2316)
        result = self.display(text)
        self.assertIn('breaks 1, 2.000s excluded', result)
        self.assertIn('5/7 intervals > 25.00 ms, max 50.00 ms', result)
        self.assertIn('missed refreshes 6, longest slow streak 2', result)
        self.assertIn('worst rolling 1s n/a', result)
        self.assertIn('1.00 ms (9/9 timestamps)', result)

    def test_tick_and_incomplete_rows(self):
        text = ('NB_UI phase=1\nTICK 0\n' + query(100, 117) +
                'TICK 1\n120000000 134000000 130000000\n'
                '130000000 9223372036854775807 141000000\n'
                '150000000 167000000 158000000\n0 0 0\n'
                '166000000 183000000 174000000\n190000000 200000000\n'
                '197000000 217000000 207000000\nTASK 1 SDLThread 1 2 3\n')
        result = self.display(text)
        self.assertIn('breaks 4', result)
        self.assertIn('0/1 intervals', result)
        # A later, complete query can supply the previously missing edges.
        result = self.display(text + 'TICK 2\n' + query(117, 134, 167, 183, 217))
        self.assertIn('breaks 0', result)
        self.assertIn('2/5 intervals', result)

    def test_no_inferred_edges(self):
        result = self.display(query(100) + query(2000))
        self.assertIn('No adjacent SurfaceView timestamps', result)
        self.assertNotIn('FPS', result)
        self.assertNotIn('missed refreshes', result)

    def test_worst_second_requires_continuity(self):
        self.assertIsNone(report.worst_second([1, 1000000000]))
        self.assertEqual(report.worst_second([1, 1000000001]), 1)
        self.assertEqual(report.worst_second([1, 1000000002]), 0)
        self.assertEqual(report.worst_second([t*1000000 for t in (1, 300, 400, 1001, 1550)]), 1)
        result = self.display(query(100, 1600), hz=50)
        self.assertIn('1/1 intervals > 30.00 ms', result)
        self.assertIn('missed refreshes 74', result)
        self.assertIn('worst rolling 1s 0 frames', result)

    def test_old_and_new_csv_with_matching_display_window(self):
        pre = self.root / 'pre.csv'
        pre.write_text(V76+'\n'+frame(1, 1000))
        self.assertNotIn('HLE yields', report.brief(report.samples(pre), 60))
        capture = self.root / 'frames.csv'
        capture.write_text('NB_FRAME '+V77+'\nNB_FRAME '+frame(2, 1017, ',0,0,0,0,2,0,-1,13000,10000')+
                           'NB_FRAME '+frame(3, 1034, ',1,2000,6,750,10,2,-1,13000,10000')+
                           'NB_FRAME '+frame(4, 1051, ',1,1000,4,500,6,0,-1,13000,10000'))
        self.lat.write_text('TICK 0\n' + query(900, 1017, 1034, 1051, 1052, 1134))
        argv = ['frame_report.py', str(capture), '--after', str(pre), '--surface',
                str(self.lat), '--range', '0.034', '0.052', '--worst', '1']
        with patch.object(sys, 'argv', argv), contextlib.redirect_stdout(io.StringIO()) as out:
            report.main()
        result = out.getvalue()
        self.assertIn('2 frames', result)
        self.assertIn('HLE yields/frame 5.0', result)
        self.assertIn('mean/p99 1.50/2.00', result)
        self.assertIn('longest yield 0.75 ms', result)
        self.assertIn('driving 2/2', result)
        self.assertIn('0/1 intervals', result)
        self.assertIn(V77, result)
        self.assertNotIn('VB locks', result)

    def test_render_diagnostics(self):
        capture = self.root / 'render.csv'
        detail = ',1,500,4,200,10,2,800,13000,10000'
        capture.write_text(V78+'\n'+frame(10, 1000, detail+',3,1,1,350,220,4096,0,6')+
                           frame(11, 1017, detail+',1,1,0,100,100,2048,7,7')+
                           frame(12, 1034, detail+',0,0,0,0,0,0,-1,3'))
        rows = report.samples(capture)
        result = report.brief(rows, 60)
        self.assertIn('HLE yields/frame 4.0', result)
        self.assertIn('VB locks/discards/retries 4/2/1', result)
        self.assertIn('discarded bytes 6144', result)
        self.assertIn('VB lock ms/frame mean/p99 0.150/0.350', result)
        self.assertIn('longest lock 0.220 ms', result)
        self.assertIn('different endpoint cores 1/2', result)
        self.assertIn('different endpoint cores n/a', report.brief(rows[-1:], 60))


if __name__ == '__main__':
    unittest.main()
