package dev.nativebridge.racer;
import static dev.nativebridge.racer.Pad.*;

public final class PadTest {
    static int checkLayouts() {
        Pad p = new Pad();
        int count=0;
        for (int width : new int[]{640,800,1280,1920,2400,2688,2880,3120,3840}) {
            for (float ratio : new float[]{1.33f,1.6f,16f/9,20f/9,21f/9}) {
                int height = Math.round(width/ratio);
                for (float density : new float[]{1f,1.5f,2.25f,2.75f,3f,3.5f,4f}) {
                    for (int cut : new int[]{0,64}) {
                        ++count;
                        p.layout(cut,0,width-cut,height,density);
                        for (int i : KEYS) {
                            Box a=p.boxes[i];
                            assert a.x>=cut && a.y>=0 && a.x+a.w<=width && a.y+a.h<=height;
                            assert a.w>0 && a.h>0;
                            if (i < FPS) assert p.bindingAt(a.x+a.w/2f,a.y+a.h/2f) == i;
                            if (i == FPS) assert p.bindingAt(a.x+a.w/2f,a.y+a.h/2f) == NONE;
                            for (int j : KEYS) if(i<j) {
                                Box b=p.boxes[j];
                                assert a.x+a.w<=b.x || b.x+b.w<=a.x || a.y+a.h<=b.y || b.y+b.h<=a.y
                                    : i+" and "+j+" overlap on "+width+" x "+height;
                            }
                        }
                        assert p.bindingAt(width/2f,height/2f) == NONE;
                    }
                }
            }
        }
        return count;
    }
    public static void main(String[] args) {
        int n=checkLayouts();
        Pad p=new Pad();
        p.down(5,GAS); p.down(7,LEFT); p.down(1,SHIFT_UP);
        assert p.update() && p.mask()==33 && p.steer()==-1;
        p.up(1); p.move(7,RIGHT);
        assert p.update() && p.mask()==1 && p.steer()==1;
        p.down(20,GAS); p.up(5);
        assert !p.update() && p.mask()==1;
        p.move(20,NONE);
        assert p.update() && p.mask()==0;
        p.move(20,BRAKE); p.down(0,SHIFT_DOWN); p.down(31,LEFT);
        assert p.update() && p.mask()==18 && p.steer()==0;
        p.clear();
        p.move(20,GAS);
        assert !p.update() && p.mask()==0 && p.steer()==0;
        p.down(3,BACK); p.down(4,START);
        assert p.update() && p.mask()==192;
        p.up(4); p.up(3);
        assert p.update() && p.mask()==0;
        System.out.println(n+" layouts passed. Steering, simultaneous presses, opposite directions, duplicate touches, slide and cancellation passed.");
    }
}
