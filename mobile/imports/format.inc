/* Included by extra.c. Win32 WCHAR is 16 bits on a host with 32-bit wchar_t.
 * Parse a bounded subset instead of passing an untrusted format to printf. */
enum { WF_CAP = 1024 };
typedef struct { uint16_t data[WF_CAP]; unsigned used; } wide_buf;

static bool put16(wide_buf *b, uint16_t ch) {
    if (b->used >= WF_CAP - 1) return false;
    b->data[b->used++] = ch;
    return true;
}
static bool append_text(wide_buf *b, const void *ptr, bool ansi, unsigned limit) {
    if (!ptr) { ptr = "(null)"; ansi = true; }
    for (unsigned i = 0; i < limit; ++i) {
        uint16_t c = ansi ? ((const unsigned char *)ptr)[i] : ((const uint16_t *)ptr)[i];
        if (!c) break;
        if (!put16(b, c)) return false;
    }
    return true;
}

static unsigned decimal(const uint16_t **s) {
    unsigned n = 0;
    while (**s >= '0' && **s <= '9') {
        n = n * 10 + *(*s)++ - '0';
        if (n > WF_CAP) break;
    }
    return n;
}

/* Common 32-bit wsprintfW conversions. The x86 caller cleans varargs. */
static void nb_wsprintfW(void) {
    wide_buf b = {0};
    const uint16_t *s = APTR(1);
    unsigned arg = 2;
    if (!s || !A32(0)) goto invalid;
    while (*s) {
        uint16_t ch = *s++;
        if (ch != '%') {
            if (!put16(&b, ch)) goto overflow;
            continue;
        }
        if (*s == '%') { ++s; if (!put16(&b, '%')) goto overflow; continue; }
        bool left = false, zero = false, hash = false;
        while (*s == '-' || *s == '0' || *s == '#') {
            if (*s == '-') left = true;
            if (*s == '0') zero = true;
            if (*s == '#') hash = true;
            ++s;
        }
        unsigned width = decimal(&s), limit = WF_CAP;
        if (*s == '.') { ++s; limit = decimal(&s); }
        if (width >= WF_CAP || limit > WF_CAP) goto overflow;
        uint16_t mod = (*s == 'h' || *s == 'l' || *s == 'w') ? *s++ : 0;
        uint16_t t = *s++;
        unsigned start = b.used;
        if (!t || t > 127 || !strchr("scSCdiuxXp", t)) goto invalid;
        uint32_t v = A32(arg++);
        if (t == 's' || t == 'S' || t == 'c' || t == 'C') {
            bool ansi = mod == 'h' || (!mod && (t == 'S' || t == 'C'));
            if (t == 'c' || t == 'C') {
                if (!put16(&b, ansi ? (uint8_t)v : (uint16_t)v)) goto overflow;
            } else if (!append_text(&b, hle_ptr(v), ansi, limit)) goto overflow;
        } else {
            char digits[16];
            bool sign = (t == 'd' || t == 'i');
            if (mod == 'h') v = sign ? (uint32_t)(int16_t)v : (uint16_t)v;
            if (sign && (int32_t)v < 0) {
                if (!put16(&b, '-')) goto overflow;
                v = 0u - v;
            }
            if (hash && v && (t == 'x' || t == 'X'))
                if (!put16(&b, '0') || !put16(&b, t)) goto overflow;
            snprintf(digits, sizeof digits, t == 'x' ? "%x" : t == 'X' || t == 'p' ? "%X" : "%u", v);
            unsigned n = (unsigned)strlen(digits);
            if (t == 'p') { zero = true; if (width < 8) width = 8; }
            unsigned min = limit == WF_CAP ? 0 : limit;
            if (zero && !left && limit == WF_CAP && width > b.used - start)
                min = width - (b.used - start);
            for (unsigned i = n; i < min; ++i) if (!put16(&b, '0')) goto overflow;
            if (!append_text(&b, digits, true, WF_CAP)) goto overflow;
        }
        unsigned n = b.used - start;
        if (width > n) {
            if (start + width >= WF_CAP) goto overflow;
            if (!left) memmove(b.data + start + width - n, b.data + start, n * 2);
            for (unsigned i = 0; i < width - n; ++i) b.data[start + (left ? n : 0) + i] = ' ';
            b.used = start + width;
        }
    }
    b.data[b.used] = 0;
    memcpy(APTR(0), b.data, 2u * (b.used + 1));
    RET(b.used,0);
overflow:
    hle_set_last_error(SMALL_BUFFER);
    if (A32(0)) MEM16(A32(0)) = 0;
    RET(0,0);
invalid:
    hle_set_last_error(INVALID_PARAMETER);
    if (A32(0)) MEM16(A32(0)) = 0;
    RET(0,0);
}

static const char *system_text(uint32_t id) {
    switch (id) {
    case 0: return "The operation completed successfully.\r\n";
    case 2: return "The system cannot find the file specified.\r\n";
    case 3: return "The system cannot find the path specified.\r\n";
    case 5: return "Access is denied.\r\n";
    case 6: return "The handle is invalid.\r\n";
    case 8: return "Not enough memory resources are available to process this command.\r\n";
    case 32: return "The process cannot access the file because it is being used by another process.\r\n";
    case 87: return "The parameter is incorrect.\r\n";
    case 120: return "This function is not supported on this system.\r\n";
    case 122: return "The data area passed to a system call is too small.\r\n";
    case 126: return "The specified module could not be found.\r\n";
    case 127: return "The specified procedure could not be found.\r\n";
    case 183: return "Cannot create a file when that file already exists.\r\n";
    default: return NULL;
    }
}

static void nb_FormatMessageW(void) {
    enum {ALLOC = 0x100, IGNORE_INSERTS = 0x200, STRING = 0x400, SYSTEM = 0x1000};
    uint32_t flags = A32(0), n = A32(5);
    wide_buf b = {0};
    if (!A32(4)) goto invalid;
    if (flags & STRING) {
        const uint16_t *s = APTR(1);
        if (!s || (flags & 0x800)) goto invalid;
        while (*s) {
            uint16_t c = *s++;
            if (c == '%' && !(flags & IGNORE_INSERTS)) {
                c = *s++;
                if (c == '0') break;
                if (c == 'n') { if (!put16(&b, '\r')) goto overflow; c = '\n'; }
                else if (c == 'r') c = '\r';
                else if (c == 't') c = '\t';
                else if (c != '%') {
                    hle_set_last_error(NOT_IMPLEMENTED);
                    RET(0,7);
                }
            }
            if (!put16(&b, c)) goto overflow;
        }
    } else if (flags & SYSTEM) {
        const char *text = system_text(A32(2));
        if (!text) { hle_set_last_error(UNKNOWN_MESSAGE); RET(0,7); }
        if (!append_text(&b, text, true, WF_CAP)) goto overflow;
    } else {
        hle_set_last_error(NOT_IMPLEMENTED);
        RET(0,7);
    }
    b.data[b.used] = 0;
    uint16_t *out = APTR(4);
    if (flags & ALLOC) {
        if (n > 65536u) goto overflow;
        if (n <= b.used) n = b.used + 1;
        out = hle_alloc(2u * n);
        if (!out) { hle_set_last_error(NO_MEMORY); RET(0,7); }
        MEM32(A32(4)) = hle_va(out);
    } else if (n <= b.used) goto overflow;
    memcpy(out, b.data, 2u * (b.used + 1));
    RET(b.used,7);
invalid:
    hle_set_last_error(INVALID_PARAMETER);
    RET(0,7);
overflow:
    hle_set_last_error(SMALL_BUFFER);
    RET(0,7);
}
