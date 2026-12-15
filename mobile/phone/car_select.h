/* Car Select in the pinned PC build. Only the game thread, under the machine
 * lock, may call these functions. Never carry guest pointers across polls. */
enum car_control { CAR_MODEL, CAR_GEAR, CAR_PAINT, CAR_INFO, CAR_EXIT, CAR_BACK, CAR_RACE, CAR_COUNT };
enum { UI_MANAGER=0x845c08, UI_FOCUS=0x845c0c, CAR_SCREEN_VT=0x6591e8,
       UI_RESOLVE=0x5ba3c0, UI_SET_FOCUS=0x58d5d0, UI_CYCLE=0x5a3010 };

static uint32_t ui_call(uint32_t method, uint32_t self, const uint32_t *arg) {
    uint32_t saved=g_ecx;
    g_ecx=self;
    uint32_t result=hle_call_guest(method,arg ? 1 : 0,arg);
    g_ecx=saved;
    return result;
}

static int car_controls(uint32_t items[CAR_COUNT]) {
    uint32_t manager=MEM32(UI_MANAGER), id=MEM32(UI_FOCUS);
    if (!manager || !id) return -1;
    uint32_t focus=ui_call(UI_RESOLVE,manager,&id), screen=0;
    for (int i=0;i<4 && focus;i++) {
        screen=MEM32(focus+0x38);
        if (screen && MEM32(screen)==CAR_SCREEN_VT) break;
        focus=screen;
    }
    if (!focus || !screen || MEM32(screen)!=CAR_SCREEN_VT) return -1;

    /* CarSelectScreen::Init (00448f60) caches the four named controls.
     * The three console buttons have unique tab orders in pc.scn.carselect. */
    items[CAR_MODEL]=MEM32(screen+0x450);
    items[CAR_GEAR]=MEM32(screen+0x444);
    items[CAR_PAINT]=MEM32(screen+0x428);
    items[CAR_INFO]=MEM32(screen+0x440);
    uint32_t list=MEM32(screen+0x0c), count=MEM32(screen+0x10);
    if (!list || count>128) return -1;
    for (uint32_t i=0;i<count;i++) {
        uint32_t slot=MEM32(list+4*i), w=slot ? MEM32(slot+4) : 0;
        if (!w) continue;
        switch (MEM32(w+0x44)) {
            case 6: items[CAR_BACK]=w; break;
            case 7: items[CAR_RACE]=w; break;
            case 8: items[CAR_EXIT]=w; break;
        }
    }
    int current=-1;
    for (int i=0;i<CAR_COUNT;i++) {
        uint32_t w=items[i];
        if (!w || MEM32(w+0x38)!=screen || (MEM32(w+0x3c)&0x1003)) items[i]=0;
        else if (w==focus) current=i;
    }
    return current;
}

static unsigned car_key(int current, unsigned key, const uint32_t items[CAR_COUNT]) {
    int next=current;
    if (key==ENTER) {
        if (current>=CAR_INFO) return ENTER; /* original button command */
        do next++; while (next<CAR_INFO && !items[next]);
        if (!items[next]) next=items[CAR_RACE] ? CAR_RACE : CAR_BACK;
    } else if (key==ESC) {
        if (current>=CAR_INFO) next=CAR_INFO;
        do next--; while (next>=0 && !items[next]);
        if (next<0) {
            /* This page ignores Escape on the car list. Activate its own
             * Back button only if the screen actually granted it focus. */
            if (!items[CAR_BACK]) return ESC;
            uint32_t id=MEM32(items[CAR_BACK]+4);
            ui_call(UI_SET_FOCUS,items[CAR_BACK],NULL);
            return id && MEM32(UI_FOCUS)==id ? ENTER : 0;
        }
    } else if (current<CAR_INFO) {
        /* TRANY has exactly two choices. The PC arrow handlers send 0x46,
         * but CarSelectScreen::Notify stores the value only on 0x44.
         * Use the widget's own click path once per press, in either direction.
         * It selects the next enabled item and emits 0x44 on success. */
        if (current==CAR_GEAR) {
            ui_call(UI_CYCLE,items[CAR_GEAR],NULL);
            return 0;
        }
        int prev=key==LEFT || key==UP;
        return current==CAR_PAINT ? (prev ? UP : DOWN) : (prev ? LEFT : RIGHT);
    } else {
        /* Description sits above the middle of the Exit / Back / Race row. */
        if (key==UP && items[CAR_INFO]) next=CAR_INFO;
        else if (key==DOWN && current==CAR_INFO) next=items[CAR_BACK] ? CAR_BACK : CAR_RACE;
        else if (key==LEFT || key==RIGHT) {
            int step=key==LEFT ? -1 : 1;
            next=current==CAR_INFO ? CAR_BACK : current;
            for (int i=0;i<3;i++) {
                next=CAR_EXIT+(next-CAR_EXIT+step+3)%3;
                if (items[next]) break;
            }
        }
    }
    if (next!=current && items[next]) ui_call(UI_SET_FOCUS,items[next],NULL);
    return 0;
}

/* A focus transition consumes the entire press, including repeats. Keep the
 * translated axis until release so a held direction cannot cross steps. */
static unsigned menu_keys(unsigned raw) {
    static unsigned previous, output, owner;
    static int routing;
    if (routing || raw==previous) return output;
    unsigned edge=raw & ~previous;
    previous=raw;
    if (!edge) {
        if (!owner) output=raw;
        else if (!(raw & owner)) output=0;
        return output;
    }
    if (atomic_load(&first_frame) && atomic_load(&phase)==MENU) {
        uint32_t items[CAR_COUNT]={0};
        routing=1;
        int current=car_controls(items);
        if (current>=0) {
            owner=edge & -edge;
            output=car_key(current,owner,items);
        }
        routing=0;
        if (current>=0) return output;
    }
    owner=0;
    return output=raw;
}
