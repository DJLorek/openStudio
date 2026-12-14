/* Campioni, stato dei plugin e file di progetto */
static size_t unb64(const char *s, unsigned char *o) {
    unsigned v = 0; int bits = 0; size_t n = 0;
    for (; *s && *s != '"'; s++) {
        int c = *s, d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (d < 0) continue;
        v = v << 6 | d; bits += 6;
        if (bits >= 8) { bits -= 8; o[n++] = v >> bits & 255; }
    }
    return n;
}
static void jSample(const char *seq, const char *req, void *arg) {
    (void)arg; unsigned char *raw = malloc(strlen(req)); size_t len = unb64(req + 2, raw);
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 2, (ma_uint32)rate);
    ma_uint64 frames = 0; void *pcm = NULL;
    if (nsmp == 512 || ma_decode_memory(raw, len, &cfg, &frames, &pcm) != MA_SUCCESS || !frames) {
        free(raw); webview_return(view, seq, 1, "\"formato non supportato\""); return;
    }
    free(raw); smp[nsmp].pcm = pcm; smp[nsmp].frames = frames;
    static char out[32000]; int p = sprintf(out, "[%d,%f,[", nsmp++, frames / rate);
    for (int i = 0; i < 2000; i++) {
        float m = 0;
        for (ma_uint64 f = frames * i / 2000; f < frames * (i + 1) / 2000; f++) { float a = fabsf(((float*)pcm)[2*f]); if (a > m) m = a; }
        p += sprintf(out + p, "%s%.3f", i ? "," : "", m > 9 ? 9 : m);
    }
    strcpy(out + p, "]]"); webview_return(view, seq, 0, out);
}
static void jPlay(const char *seq, const char *req, void *arg) {
    (void)arg; int id, t; double delay, off, dur, speed; float l, r;
    if (sscanf(req, "[%d,%d,%lf,%lf,%lf,%lf,%f,%f]", &id, &t, &delay, &off, &dur, &speed, &l, &r) == 8 && id >= 0 && id < nsmp && t >= 0 && t < TRACKS) {
        ma_spinlock_lock(&lock);
        for (int i = 0; i < 128; i++) if (!voice[i].on) {
            voice[i] = (Voice){ 1, id, t, now + (ma_uint64)(delay * rate), off * rate, (off + dur) * rate, speed, l, r };
            break;
        }
        ma_spinlock_unlock(&lock);
    }
    webview_return(view, seq, 0, "");
}

/* IBStream in memoria per getState/setState */
typedef struct { struct Steinberg_IBStreamVtbl *vt; unsigned char *b; size_t len, cap, pos; } Stream;
static int s_read(Stream *s, void *d, int n, int *done) {
    size_t k = s->pos < s->len ? s->len - s->pos : 0; if (k > (size_t)n) k = n;
    if (k) memcpy(d, s->b + s->pos, k);
    s->pos += k; if (done) *done = (int)k; return 0;
}
static int s_write(Stream *s, void *d, int n, int *done) {
    if (s->pos + n > s->cap) { s->cap = (s->pos + n) * 2; s->b = realloc(s->b, s->cap); }
    memcpy(s->b + s->pos, d, n); s->pos += n; if (s->pos > s->len) s->len = s->pos;
    if (done) *done = n; return 0;
}
static int s_seek(Stream *s, long long p, int mode, long long *res) {
    long long q = p + (mode == 1 ? (long long)s->pos : mode == 2 ? (long long)s->len : 0);
    if (q < 0) return 1;
    s->pos = q; if (res) *res = q; return 0;
}
static int s_tell(Stream *s, long long *p) { *p = s->pos; return 0; }
static struct Steinberg_IBStreamVtbl svt = { qi, ref, ref, (void*)s_read, (void*)s_write, (void*)s_seek, (void*)s_tell };
/* l'interfaccia deve partire dallo stato del processore */
static void ed_sync(Ed *e) {
    if (!e || !e->ctl) return;
    Stream s = { &svt, 0, 0, 0, 0 };
    if (e->comp->lpVtbl->getState(e->comp, (void*)&s) == 0) { s.pos = 0; e->ctl->lpVtbl->setComponentState(e->ctl, (void*)&s); }
    free(s.b);
}
static Plug *at(int n, int j) {
    if (j < 0) { for (int i = 0; i < nslots; i++) if (slot[i].id == n) return &slot[i].p; return NULL; }
    return n >= 0 && n < TRACKS && j < FX ? &fx[n][j] : NULL;
}
static void jState(const char *seq, const char *req, void *arg) {
    (void)arg; int n, j; Stream s = { &svt, 0, 0, 0, 0 }; Plug *p = NULL;
    if (sscanf(req, "[%d,%d]", &n, &j) == 2) p = at(n, j);
    if (p && p->comp) p->comp->lpVtbl->getState(p->comp, (void*)&s);
    char *o = malloc(s.len * 2 + 3), *w = o; *w++ = '"'; /* esadecimale */
    for (size_t i = 0; i < s.len; i++) w += sprintf(w, "%02x", s.b[i]);
    strcpy(w, "\""); webview_return(view, seq, 0, o); free(o); free(s.b);
}
static void jSetState(const char *seq, const char *req, void *arg) {
    (void)arg; int n, j, skip = 0; Plug *p = NULL;
    if (sscanf(req, "[%d,%d,\"%n", &n, &j, &skip) == 2 && skip) p = at(n, j);
    if (p && p->comp) {
        Stream s = { &svt, 0, 0, 0, 0 }; unsigned b;
        for (const char *h = req + skip; sscanf(h, "%2x", &b) == 1; h += 2) { unsigned char c = b; int d; s_write(&s, &c, 1, &d); }
        s.pos = 0; p->comp->lpVtbl->setState(p->comp, (void*)&s);
        if (p->ed && p->ed->ctl) { s.pos = 0; p->ed->ctl->lpVtbl->setComponentState(p->ed->ctl, (void*)&s); }
        free(s.b);
    }
    webview_return(view, seq, 0, "");
}

static char *choose(int save) {
    GtkWidget *d = gtk_file_chooser_dialog_new(save ? "Salva progetto" : "Apri progetto", NULL,
        save ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN, "Annulla", GTK_RESPONSE_CANCEL, "OK", GTK_RESPONSE_ACCEPT, NULL);
    if (save) {
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), "progetto.osp");
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
    }
    char *path = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
    gtk_widget_destroy(d); return path;
}
static void jSave(const char *seq, const char *req, void *arg) {
    (void)arg; unsigned char *raw = malloc(strlen(req)); size_t len = unb64(req + 2, raw);
    char *path = choose(1); int ok = 0;
    if (path) { FILE *f = fopen(path, "wb"); if (f) { ok = fwrite(raw, 1, len, f) == len; ok &= !fclose(f); } g_free(path); if (!ok) fprintf(stderr, "salvataggio fallito\n"); }
    free(raw); webview_return(view, seq, 0, ok ? "true" : "false");
}
static void jOpen(const char *seq, const char *req, void *arg) {
    (void)req; (void)arg; char *path = choose(0), *data = NULL; gsize len;
    if (path) g_file_get_contents(path, &data, &len, NULL);
    webview_return(view, seq, 0, data ? data : "null");
    g_free(data); g_free(path);
}
static void jPeaks(const char *seq, const char *req, void *arg) {
    (void)req; (void)arg; char out[1024], *w = out; *w++ = '[';
    for (int t = 0; t < TRACKS; t++) { w += sprintf(w, "%s%.3f", t ? "," : "", peak[t] > 9 ? 9 : peak[t]); peak[t] = 0; }
    strcpy(w, "]"); webview_return(view, seq, 0, out);
}
static void bind_project(void) {
    webview_bind(view, "nPeaks", jPeaks, NULL);
    webview_bind(view, "nSample", jSample, NULL); webview_bind(view, "nPlay", jPlay, NULL);
    webview_bind(view, "nState", jState, NULL); webview_bind(view, "nSetState", jSetState, NULL);
    webview_bind(view, "nSave", jSave, NULL); webview_bind(view, "nOpen", jOpen, NULL);
}
