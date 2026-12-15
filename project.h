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
        for (int i = 0; i < VOICES; i++) if (!voice[i].on) {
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
/* esportazione: il dispositivo si ferma e il motore gira "a mano", più veloce del tempo reale */
static char *wav_path; static ma_encoder enc; static int enc_open; static ma_uint64 rendered;
static float render_block(int n, int write) {
    static float buf[BLOCK * 2]; float top = 0;
    audio(&dev, buf, NULL, n);
    for (int i = 0; i < n * 2; i++) if (fabsf(buf[i]) > top) top = fabsf(buf[i]);
    if (write && enc_open) ma_encoder_write_pcm_frames(&enc, buf, n, NULL);
    return top;
}
static void jRenderBegin(const char *seq, const char *req, void *arg) {
    (void)req; (void)arg; int ok = 0;
    g_free(wav_path);
    GtkWidget *d = gtk_file_chooser_dialog_new("Esporta audio", NULL, GTK_FILE_CHOOSER_ACTION_SAVE,
        "Annulla", GTK_RESPONSE_CANCEL, "Esporta", GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), "brano.wav");
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
    wav_path = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
    gtk_widget_destroy(d);
    if (wav_path) {
        ma_device_stop(&dev);
        for (int i = 0; i < nq; i++) q[i].at = now; /* restano solo i note off */
        for (int i = 0; i < (int)(2 * rate) / BLOCK; i++) render_block(BLOCK, 0); /* scarica le code */
        nq = 0; memset(voice, 0, sizeof voice);
        ma_encoder_config cfg = ma_encoder_config_init(ma_encoding_format_wav, ma_format_f32, 2, (ma_uint32)rate);
        enc_open = ok = ma_encoder_init_file(wav_path, &cfg, &enc) == MA_SUCCESS; rendered = 0;
        if (!ok) ma_device_start(&dev);
    }
    webview_return(view, seq, 0, ok ? "true" : "false");
}
/* produce audio fino al secondo indicato (tempo del brano) */
static void jRenderTo(const char *seq, const char *req, void *arg) {
    (void)arg; double t = 0;
    if (enc_open && sscanf(req, "[%lf]", &t) == 1) {
        ma_uint64 target = (ma_uint64)(t * rate + .5);
        while (rendered < target) {
            int n = target - rendered > BLOCK ? BLOCK : (int)(target - rendered);
            render_block(n, 1); rendered += n;
        }
    }
    webview_return(view, seq, 0, "");
}
static void jRenderEnd(const char *seq, const char *req, void *arg) {
    (void)req; (void)arg; int ok = enc_open;
    if (enc_open) { /* coda di riverberi e rilasci: fino al silenzio, al massimo 10 secondi */
        int quiet = 0;
        for (long i = 0; i < (long)(10 * rate / BLOCK) && quiet < 50; i++) quiet = render_block(BLOCK, 1) < 0.0001f ? quiet + 1 : 0;
        ma_encoder_uninit(&enc); enc_open = 0;
        nq = 0; memset(voice, 0, sizeof voice); ma_device_start(&dev);
    }
    webview_return(view, seq, 0, ok ? "true" : "false");
}
/* parametri automatizzabili di un plugin: [[id,"nome"],...] */
static void jParams(const char *seq, const char *req, void *arg) {
    (void)arg; int n, j; Plug *p = NULL; char *out = strdup("[]");
    if (sscanf(req, "[%d,%d]", &n, &j) == 2) p = at(n, j);
    if (p && p->ed && p->ed->ctl) {
        struct Steinberg_Vst_IEditController *c = p->ed->ctl;
        int count = c->lpVtbl->getParameterCount(c); if (count > 3000) count = 3000;
        char *w = out = realloc(out, (size_t)count * 160 + 8); *w++ = '[';
        for (int i = 0; i < count; i++) {
            struct Steinberg_Vst_ParameterInfo pi; memset(&pi, 0, sizeof pi);
            if (c->lpVtbl->getParameterInfo(c, i, &pi) != 0 || !(pi.flags & 1) || (pi.flags & 2)) continue;
            char *u = g_utf16_to_utf8((const gunichar2*)pi.title, -1, NULL, NULL, NULL); if (!u) continue;
            for (char *k = u; *k; k++) if (*k == '"' || *k == '\\' || (unsigned char)*k < 32) *k = ' ';
            if (strlen(u) > 100) u[100] = 0;
            w += sprintf(w, "%s[%u,\"%s\"]", w[-1] == '[' ? "" : ",", (unsigned)pi.id, u); g_free(u);
        }
        strcpy(w, "]");
    }
    webview_return(view, seq, 0, out); free(out);
}
/* [n,j] -> [id,"nome"] se l'ultimo parametro toccato appartiene a quel plugin, altrimenti null */
static void jLast(const char *seq, const char *req, void *arg) {
    (void)arg; int n, j; Plug *p = NULL; char out[300] = "null";
    if (sscanf(req, "[%d,%d]", &n, &j) == 2) p = at(n, j);
    if (p && p->ed && p->ed->ctl && last_ed == p->ed) {
        struct Steinberg_Vst_IEditController *c = p->ed->ctl; int count = c->lpVtbl->getParameterCount(c);
        for (int i = 0; i < count; i++) {
            struct Steinberg_Vst_ParameterInfo pi; memset(&pi, 0, sizeof pi);
            if (c->lpVtbl->getParameterInfo(c, i, &pi) != 0 || pi.id != last_id) continue;
            char *u = g_utf16_to_utf8((const gunichar2*)pi.title, -1, NULL, NULL, NULL);
            if (u) { for (char *k = u; *k; k++) if (*k == '"' || *k == '\\' || (unsigned char)*k < 32) *k = ' '; if (strlen(u) > 100) u[100] = 0;
                     snprintf(out, sizeof out, "[%u,\"%s\"]", (unsigned)pi.id, u); g_free(u); }
            break;
        }
    }
    webview_return(view, seq, 0, out);
}
static void jParam(const char *seq, const char *req, void *arg) {
    (void)arg; int n, j; unsigned id; double v; Plug *p = NULL;
    if (sscanf(req, "[%d,%d,%u,%lf]", &n, &j, &id, &v) == 4) p = at(n, j);
    if (p && p->ed && p->ed->ctl) { void *keep = last_ed; unsigned keepid = last_id; /* l'interfaccia del plugin si aggiorna, il processore riceve il valore */
        p->ed->ctl->lpVtbl->setParamNormalized(p->ed->ctl, id, v < 0 ? 0 : v > 1 ? 1 : v);
        h_perform(p->ed, id, v); last_ed = keep; last_id = keepid; /* l'automazione non conta come "toccato" */
    }
    webview_return(view, seq, 0, "");
}
/* file trascinati: la webview proverebbe ad aprirli, li importiamo invece come campioni */
#include <webkit2/webkit2.h>
static void import_uri(const char *uri) {
    char *path = g_filename_from_uri(uri, NULL, NULL), *data = NULL; gsize len = 0;
    if (!path) return;
    char *low = g_ascii_strdown(path, -1);
    int audio_file = g_str_has_suffix(low, ".wav") || g_str_has_suffix(low, ".mp3") || g_str_has_suffix(low, ".flac");
    if (audio_file && g_file_get_contents(path, &data, &len, NULL)) {
        char *base = g_path_get_basename(path);
        char *n64 = g_base64_encode((const guchar*)base, strlen(base)), *d64 = g_base64_encode((const guchar*)data, len);
        char *js = g_strdup_printf("window.nativeImport('%s','%s')", n64, d64);
        webview_eval(view, js);
        g_free(js); g_free(n64); g_free(d64); g_free(base);
    } else fprintf(stderr, "[drop] non importato (servono WAV, MP3 o FLAC): %s\n", path);
    g_free(data); g_free(low); g_free(path);
}
static gboolean on_policy(WebKitWebView *w, WebKitPolicyDecision *d, WebKitPolicyDecisionType type, gpointer u) {
    (void)w; (void)u;
    WebKitURIRequest *rq = type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE
        ? webkit_response_policy_decision_get_request(WEBKIT_RESPONSE_POLICY_DECISION(d))
        : webkit_navigation_action_get_request(webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(d)));
    const char *uri = webkit_uri_request_get_uri(rq);
    fprintf(stderr, "[nav] tipo %d: %.200s\n", (int)type, uri);
    if (!g_str_has_prefix(uri, "file:") || g_str_has_suffix(uri, ".html")) return FALSE; /* l'interfaccia passa */
    fprintf(stderr, "[drop] %s\n", uri);
    webkit_policy_decision_ignore(d);
    import_uri(uri);
    return TRUE;
}
/* elenco di URI ricevuto dall'interfaccia */
static void jDrop(const char *seq, const char *req, void *arg) {
    (void)arg;
    for (const char *p = strstr(req, "file://"); p; p = strstr(p + 7, "file://")) {
        size_t n = strcspn(p, "\"\\ ");
        char *uri = g_strndup(p, n); import_uri(uri); g_free(uri);
    }
    webview_return(view, seq, 0, "");
}
/* drag da un altro programma: i percorsi si leggono a livello GTK, WebKit non li dà alla pagina */
static char **dropped;
static void on_drag_data(GtkWidget *w, GdkDragContext *c, int x, int y, GtkSelectionData *data, guint info, guint time, gpointer u) {
    (void)w; (void)c; (void)x; (void)y; (void)info; (void)time; (void)u;
    char **uris = gtk_selection_data_get_uris(data);
    if (uris && uris[0]) {
        if (!dropped) fprintf(stderr, "[drop] file sopra la finestra: %s\n", uris[0]);
        g_strfreev(dropped); dropped = uris;
    }
    else g_strfreev(uris);
}
/* emission hook: gira prima dei gestori di WebKit, che altrimenti fermano il segnale */
static gboolean on_drag_drop(GSignalInvocationHint *hint, guint n, const GValue *params, gpointer web) {
    (void)hint;
    if (n < 2 || g_value_get_object(&params[0]) != web) return TRUE;
    GdkDragContext *c = g_value_get_object(&params[1]);
    fprintf(stderr, "[drop] rilascio ricevuto, file: %u\n", dropped ? g_strv_length(dropped) : 0);
    /* i drag interni (campione -> playlist) restano a WebKit */
    if (!gtk_drag_get_source_widget(c)) {
        /* esterno: WebKit non deve riceverlo, altrimenti apre il file */
        g_signal_stop_emission_by_name(web, "drag-drop");
        for (int i = 0; dropped && dropped[i]; i++) { fprintf(stderr, "[drop] %s\n", dropped[i]); import_uri(dropped[i]); }
        gtk_drag_finish(c, TRUE, FALSE, n > 4 ? g_value_get_uint(&params[4]) : GDK_CURRENT_TIME);
    }
    g_strfreev(dropped); dropped = NULL;
    return TRUE; /* TRUE = l'aggancio resta attivo */
}
static void bind_project(void) {
    GtkWidget *web = GTK_WIDGET(webview_get_native_handle(view, WEBVIEW_NATIVE_HANDLE_KIND_BROWSER_CONTROLLER));
    g_signal_connect(web, "drag-data-received", G_CALLBACK(on_drag_data), NULL);
    g_signal_add_emission_hook(g_signal_lookup("drag-drop", GTK_TYPE_WIDGET), 0, on_drag_drop, web, NULL);
    g_signal_connect(webview_get_native_handle(view, WEBVIEW_NATIVE_HANDLE_KIND_BROWSER_CONTROLLER), "decide-policy", G_CALLBACK(on_policy), NULL);
    webview_bind(view, "nDrop", jDrop, NULL);
    webview_bind(view, "nRenderBegin", jRenderBegin, NULL); webview_bind(view, "nRenderTo", jRenderTo, NULL);
    webview_bind(view, "nParams", jParams, NULL); webview_bind(view, "nLast", jLast, NULL); webview_bind(view, "nParam", jParam, NULL); webview_bind(view, "nRenderEnd", jRenderEnd, NULL);
    webview_bind(view, "nPeaks", jPeaks, NULL);
    webview_bind(view, "nSample", jSample, NULL); webview_bind(view, "nPlay", jPlay, NULL);
    webview_bind(view, "nState", jState, NULL); webview_bind(view, "nSetState", jSetState, NULL);
    webview_bind(view, "nSave", jSave, NULL); webview_bind(view, "nOpen", jOpen, NULL);
}
