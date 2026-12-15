/*
 * wide.c - the retail game on a display that is wider than 4:3.
 *
 * The game lays its interface out in a space of 800 x 600 and stretches that
 * over the picture. How large the space is, and where in it everything goes,
 * are text files of the game's own. For a wide picture, copies of them are
 * written to the save folder, where the game looks first: the space is wider,
 * what was in the middle stays there, what belongs to an edge of the road
 * moves out to it, and what covered the whole picture still does. Nothing is
 * stretched, and the game's own arithmetic for the mouse and for clipping
 * stays right.
 *
 * The size of the picture is in one more such file.
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdint.h>
#include <math.h>

#define WIDE 800
#define HIGH 600
/* These are used by the two menu-mode predicates in sub_0053F280. */
uint32_t nb_wide_width = WIDE, nb_wide_height = HIGH;

/* Called after the active camera's animation and before the original projection
 * and frustum calculation. The viewport passed here already includes the
 * clipping factors from 0x54D412–0x54D499. Keep the vertical angle unchanged.
 * Smaller views (mirrors and preview windows) retain their own projection. */
void nb_wide_lens(float width, float height, volatile float *lens) {
    float angle = lens[0], aspect = lens[1];
    if (!(width >= (float)nb_wide_width - 0.5f && height > 0 && aspect > 0 &&
          angle > 0 && angle < 180)) return;
    /* Retail full-screen viewports count both end points (+1). The
     * actual D3D viewport is exclusive. Cropped views carry their own size. */
    if (fabsf(width-(nb_wide_width+1))<.01f && fabsf(height-(nb_wide_height+1))<.01f) {
        width=(float)nb_wide_width;
        height=(float)nb_wide_height;
    }
    float target = width / height;
    float scale = target / aspect;
    if (!(scale > 1.001f && isfinite(scale))) return;
    const float half_rad = 3.14159265358979323846f / 360.0f;
    lens[0] = atanf(tanf(angle * half_rad) * scale) / half_rad;
    lens[1] = target;
}

enum { CENTRE, EDGES };         /* a part keeps its distance from the middle, or from the nearest edge */

typedef struct { char *p; size_t n; } text;
typedef struct { uint32_t at, size; const char *name; text now; int visited; } entry;        /* a file of the archive */
static struct { text file; entry *e; uint32_t n; } g_archive;
static int failed;
static int g_space;                                                             /* how wide it is now */

/* ---- files ---- */
static text load(const char *dir, const char *name) {
    char path[1400];
    text t = { NULL, 0 };
    long n;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return t;
    if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) >= 0 && (t.p = (char *)malloc((size_t)n + 1))) {
        rewind(f);
        t.n = fread(t.p, 1, (size_t)n, f), t.p[t.n] = 0;
        if (t.n != (size_t)n) { free(t.p); t.p = NULL; failed = 1; }
    }
    fclose(f);
    return t;
}
static void store(const char *dir, const char *name, text t) {
    char path[1400], temp[1410];
    if (failed) return;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    for (char *s = path + strlen(dir) + 1; (s = strchr(s, '/')); *s++ = '/') *s = 0, mkdir(path, 0700);
    snprintf(temp, sizeof temp, "%s.new", path);
    FILE *f = fopen(temp, "wb");
    if (!f) { failed = 1; return; }
    int ok = fwrite(t.p, 1, t.n, f) == t.n;
    if (fclose(f) || !ok || rename(temp, path)) { failed = 1; unlink(temp); }
}
static void add(text *t, const char *s, size_t n) {
    if (failed || !n) return;
    char *p = (char *)realloc(t->p, t->n + n + 1);
    if (!p) { failed = 1; return; }
    memcpy(p + t->n, s, n), t->p = p, t->n += n, p[t->n] = 0;
}

/* ---- layouts ---- */
static uint32_t be32(const char *p) {
    const uint8_t *b = (const uint8_t *)p;
    return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
}
static void put_be32(char *p, uint32_t v) { p[0] = (char)(v >> 24), p[1] = (char)(v >> 16), p[2] = (char)(v >> 8), p[3] = (char)v; }

static const char *line_end(const char *p, const char *end) {
    const char *e = (const char *)memchr(p, '\n', (size_t)(end - p));
    return e ? e + 1 : end;
}
static text widened(text in, int how, int car_select);
static void widen_children(const char *name, size_t n, int how) {
    while (n && isspace((unsigned char)name[n - 1])) n--;
    for (uint32_t i = 0; i < g_archive.n; i++) {
        entry *e = &g_archive.e[i];
        if (strlen(e->name) != n || strncasecmp(e->name, name, n) || e->visited) continue;
        e->visited = 1;
        e->now = widened((text){ g_archive.file.p + e->at, e->size }, how,
                         !strcasecmp(e->name,"pc\\pc.scn.carselect"));
    }
}
/* Pages shown inside a screen's <VIEW>, which is moved itself. */
static int is_page(const char *section) {
    static const char *const pages[] = { "Audio", "Controls", "Credits", "DeadZone", "DriverProfile", "ForceFeedback", "FreeRun", "GameOpts",
                                         "Graphics", "HUD", "Language", "LapKnockout", "QuotaChallenge", "SingleRace", "Tournament" };
    for (size_t i = 0; i < sizeof pages / sizeof *pages; i++) {
        size_t n = strlen(pages[i]);
        if (!strncmp(section + 1, pages[i], n) && section[1 + n] == '.') return 1;
    }
    return 0;
}
/* The two black panels under the preview originally have different widths.
 * Blend the floor into the backdrop, using the same alpha on both sides of
 * their common edge. The car, its reflection and the console stay separate. */
static void showroom_floor(text *out, int lower) {
    int top=lower ? 132 : 0, bottom=lower ? 232 : 132;
    char panel[512];
    int n=snprintf(panel,sizeof panel,
        "GUI.mStyle=GS_DISABLE\r\nGUI.mBounds=[0, %d] %d, %d\r\n"
        "GImageBox.mBoxStyle=IBS_FILL|IBS_GOURAUD\r\n"
        "GImageBox.mColorUL=[%d, 0, 0, 0]\r\nGImageBox.mColorUR=[%d, 0, 0, 0]\r\n"
        "GImageBox.mColorBL=[%d, 0, 0, 0]\r\nGImageBox.mColorBR=[%d, 0, 0, 0]\r\n"
        "GUI.mTabOrder=%d\r\nGUI.mZOrder=%d\r\n\r\n",
        lower ? 480 : 340,g_space,lower ? 120 : 140,top,top,bottom,bottom,24+lower,25+lower);
    if (n<0 || (size_t)n>=sizeof panel) { failed=1; return; }
    add(out,panel,(size_t)n);
}

/* A layout is sections of "name=value" lines, one section for each part. */
static text widened(text in, int how, int car_select) {
    text out = { NULL, 0 };
    const char *end = in.p + in.n;
    for (const char *section = in.p, *next; section < end; section = next) {
        const char *children = NULL, *children_end = NULL, *bounds = NULL;
        int x = 0, y = 0, w = 0, h = 0, title = 0;
        next = line_end(section, end);
        while (next < end && *next != '[') {
            const char *e = line_end(next, end);
            if (e - next > 9 && !strncasecmp(next, "CHILDREN=", 9)) children = next + 9, children_end = e;
            if (e - next > 12 && !strncasecmp(next, "GUI.mBounds=", 12) &&
                sscanf(next + 12, " [ %d , %d ] %d , %d", &x, &y, &w, &h) == 4) bounds = next;
            if (e - next > 17 && !strncasecmp(next, "GUI.mFont=Ptitles", 17)) title = 1;        /* the screen's name, at the left */
            next = e;
        }
        if (!bounds || is_page(section)) { add(&out, section, (size_t)(next - section)); continue; }
        int more = g_space - WIDE, middle = x * 2 + w;
        /* Cover the canvas with the original background art at uniform
         * scale. Paired upper/lower panels meet at y=100. Only the margins
         * of decorative art may be clipped, never text, HUD or controls. */
        const char *header_end=line_end(section,next);
        if (car_select && header_end-section>=17 &&
            (!strncasecmp(section,"[plat1.GImageBox]",17) ||
             !strncasecmp(section,"[plat2.GImageBox]",17))) {
            add(&out,section,(size_t)(header_end-section));
            showroom_floor(&out,section[5]=='1');
            continue;
        }
        const char *dot=memchr(section,'.',(size_t)(header_end-section));
        int art=dot && header_end-dot>=14 && (!strncasecmp(dot,".GSimpleImage]",14) ||
                                               !strncasecmp(dot,".GStaticImage]",14));
        if (art && x==0 && w==WIDE && h>=100) {
            int scaled=(h*g_space+WIDE/2)/WIDE;
            if (y==0 && h==100) y=h-scaled;
            else if (y!=100) y-=(scaled-h)/2;
            w=g_space;
            h=scaled;
        } else if (x <= 0 && x + w >= WIDE) {                          /* all across */
            w += more;
            if (children) widen_children(children, (size_t)(children_end - children), strncasecmp(section, "[<HUD", 5) ? how : EDGES);
        } else if (x <= 0 && x + w == WIDE / 2) {               /* the two halves of a bar */
            w += more / 2;
        } else if (x == WIDE / 2 && x + w >= WIDE) {
            x += more / 2, w += more - more / 2;
        } else if (title || (how == EDGES && middle <= WIDE * 2 / 3)) {
            ;
        } else if (how == CENTRE || middle < WIDE * 4 / 3) {
            x += more / 2;
        } else {
            x += more;
        }
        char line[96];
        int n = snprintf(line, sizeof line, "GUI.mBounds=[%d, %d] %d, %d\r\n", x, y, w, h);
        const char *after = line_end(bounds, end);
        add(&out, section, (size_t)(bounds - section)), add(&out, line, (size_t)n), add(&out, after, (size_t)(next - after));
    }
    return out;
}

/* "BIGF", its size, the number of files and the directory's size, both with
 * the high byte first; then for each file its place, its size and its name. */
static int open_archive(const char *game, const char *name) {
    text f = load(game, name);
    if (f.n < 16 || memcmp(f.p, "BIGF", 4)) { free(f.p); return 0; }
    uint32_t n = be32(f.p + 8), got = 0;
    uint32_t dir_end = be32(f.p + 12);
    if (!n || n > 4096 || dir_end < 16 || dir_end > f.n) { free(f.p); return 0; }
    entry *e = (entry *)calloc(n, sizeof *e);
    for (size_t at = 16; e && got < n && at + 9 <= dir_end; got++) {
        e[got].at = be32(f.p + at), e[got].size = be32(f.p + at + 4), e[got].name = f.p + at + 8;
        if (!memchr(e[got].name, 0, dir_end - at - 8) || e[got].at < dir_end ||
            e[got].at > f.n || e[got].size > f.n - e[got].at) break;
        at += 8 + strlen(e[got].name) + 1;
    }
    if (!e || got != n) { free(f.p), free(e); return 0; }
    g_archive.file = f, g_archive.e = e, g_archive.n = n;
    return 1;
}
static void close_archive(const char *save, const char *name) {         /* the changed ones go to its end */
    text out = { NULL, 0 };
    size_t at = 16;
    add(&out, g_archive.file.p, g_archive.file.n);
    for (uint32_t i = 0; i < g_archive.n; i++) {
        entry *e = &g_archive.e[i];
        if (e->now.p) {
            while (!failed && (out.n & 3)) add(&out, "", 1);
            if (failed) { free(e->now.p); continue; }
            put_be32(out.p + at, (uint32_t)out.n), put_be32(out.p + at + 4, (uint32_t)e->now.n);
            add(&out, e->now.p, e->now.n), free(e->now.p);
        }
        at += 8 + strlen(e->name) + 1;
    }
    if (!failed) put_be32(out.p + 4, (uint32_t)out.n);
    store(save, name, out);
    free(out.p), free(g_archive.file.p), free(g_archive.e);
    memset(&g_archive, 0, sizeof g_archive);
}

/* ---- the size of the picture ---- */
/* The English resource is indexed by byte offsets. Overwrite only exact
 * UTF-16LE matches in a private copy, without shifting adjacent strings. */
static void quit_labels(const char *game, const char *save) {
    static const char name[]="Text/unicodeText.ENG";
    static const struct { unsigned id; const char *original, *label; } labels[]={
        {743, "Are you sure you want to exit to Windows?", "Are you sure you want to quit the game?"},
        {750, "Quit to Windows", "Quit Game"},
        {1556, "Exit to Windows", "Exit Game"},
        {1559, "Are you sure you want to exit to Windows?", "Are you sure you want to quit the game?"},
        {1568, "Exit the game and return to the Windows Desktop", "Quit the game and return to your device"}
    };
    text data=load(game,name);
    if (!data.p) return;
    for (unsigned i=0;i<sizeof labels/sizeof labels[0];i++) {
        size_t index=4*labels[i].id, len=strlen(labels[i].original), n=strlen(labels[i].label);
        if (index+4>data.n || n>len) goto done;
        uint32_t pos;
        memcpy(&pos,data.p+index,4);
        if (pos>data.n || data.n-pos<2*(len+1)) goto done;
        char *s=data.p+pos;
        for (size_t j=0;j<=len;j++)
            if (s[j*2]!=labels[i].original[j] || s[j*2+1]) goto done;
        for (size_t j=0;j<len;j++) s[j*2]=j<n ? labels[i].label[j] : 0;
    }
    store(save,name,data);
done:
    free(data.p);
}

static void picture(const char *save, uint32_t width, uint32_t height) {
    static const char name[] = "Documents/EA Games/Need For Speed Hot Pursuit 2/rendercaps.ini";
    float gamma = 1;
    int mipmap = 1;
    char line[600];
    text t = load(save, name);                                  /* what the player chose stays */
    const char *p;
    if (t.p && (p = strstr(t.p, "GammaScale="))) gamma = strtof(p + 11, NULL);
    if (t.p && (p = strstr(t.p, "MipMap="))) mipmap = atoi(p + 7);
    free(t.p);
    t.p = line;
    t.n = (size_t)snprintf(line, sizeof line,
        "[Graphics]\r\nFullscreen=1\r\nGammaScale=%f\r\nMipMap=%d\r\nLimitResolution=0\r\nScreenModeIndex=0\r\nBDepth=32\r\n"
        "ZDepth=24\r\nStencil=8\r\nWidth=%u\r\nHeight=%u\r\n\r\n\r\n[GraphicsFE]\r\nScreenModeIndex=0\r\nBDepth=32\r\n"
        "ZDepth=24\r\nStencil=8\r\nWidth=%u\r\nHeight=%u\r\n\r\n\r\n", (double)gamma, mipmap, width, height, width, height);
    store(save, name, t);
}

int nb_wide_layout(const char *game, const char *save, uint32_t width, uint32_t height) {
    static const char archive[] = "FrontEnd/gui/GUI.viv", space[] = "FrontEnd/gui/system/GDC.ini";
    static const char *const screens[] = { "FrontEnd/gui/system/GInterface.gui", "FrontEnd/gui/system/GDialogs.gui" };
    char path[1400], line[64];

    if (!game || !save || !width || !height || width > 32768 || height > 32768 ||
        strlen(game) > 1200 || strlen(save) > 1200 || !strcmp(game, save)) return -1;
    failed = 0;
    nb_wide_width = width;
    nb_wide_height = height;
    quit_labels(game,save);
    picture(save, width, height);
    g_space = (int)((width * HIGH + height / 2) / height);
    if (g_space <= WIDE) {                                      /* as the game came */
        snprintf(path, sizeof path, "%s/%s", save, archive), unlink(path);
        snprintf(path, sizeof path, "%s/%s", save, space), unlink(path);
        for (int i = 0; i < 2; i++) snprintf(path, sizeof path, "%s/%s", save, screens[i]), unlink(path);
        return failed;
    }
    if (!open_archive(game, archive)) { fprintf(stderr, "[layout] %s/%s is not what was expected\n", game, archive); return -1; }
    for (int i = 0; i < 2; i++) {
        text in = load(game, screens[i]), out;
        if (!in.p) { fprintf(stderr, "[layout] no %s\n", screens[i]); failed = 1; continue; }
        out = widened(in, CENTRE, 0);
        store(save, screens[i], out);
        free(in.p), free(out.p);
    }
    close_archive(save, archive);
    int n = snprintf(line, sizeof line, "[VIEWSPACE]\r\nPC=[0,0]  %d,%d\r\n", g_space, HIGH);
    store(save, space, (text){ line, (size_t)n });
    return failed;
}
