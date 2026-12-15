/* Finestre grafiche dei plugin (GTK3 + X11) */
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <glib-unix.h>
#include <gtk/gtkx.h>

typedef struct { struct Steinberg_Vst_IParamValueQueueVtbl *vt; unsigned id; double val; } Queue;

typedef struct Ed {
    struct Steinberg_Vst_IComponentHandlerVtbl *handler; /* primo campo */
    struct Steinberg_Vst_IParameterChangesVtbl *pvt;
    struct Steinberg_Vst_IComponent *comp;
    struct Steinberg_Vst_IEditController *ctl;
    struct Steinberg_IPlugView *view;
    GtkWidget *win, *area; int own;
    unsigned id[64]; double val[64]; int n; /* in attesa, protetti da plock */
    ma_spinlock plock;
    Queue q[64]; int nq; /* copia letta dal processore */
} Ed;

/* run loop richiesto dai plugin Linux */
typedef struct { void *h; guint src; int fd; } Src;
static Src srcs[256];
static gboolean on_fd(gint fd, GIOCondition c, gpointer h) {
    (void)c; struct Steinberg_Linux_IEventHandler *e = h; e->lpVtbl->onFDIsSet(e, fd); return TRUE; }
static gboolean on_timer(gpointer h) { struct Steinberg_Linux_ITimerHandler *t = h; t->lpVtbl->onTimer(t); return TRUE; }
static int keep_src(void *h, guint src) {
    for (int i = 0; i < 256; i++) if (!srcs[i].h) { srcs[i].h = h; srcs[i].src = src; return 0; }
    g_source_remove(src); return 1;
}
static Steinberg_tresult rl_addfd(void *s, void *h, int fd) { (void)s; return keep_src(h, g_unix_fd_add(fd, G_IO_IN, on_fd, h)); }
static Steinberg_tresult rl_addtimer(void *s, void *h, Steinberg_uint64 ms) { (void)s; return keep_src(h, g_timeout_add((guint)ms, on_timer, h)); }
static Steinberg_tresult rl_del(void *s, void *h) {
    (void)s; for (int i = 0; i < 256; i++) if (srcs[i].h == h) { g_source_remove(srcs[i].src); srcs[i].h = NULL; }
    return 0;
}
static struct Steinberg_Linux_IRunLoopVtbl rlvt = { qi, ref, ref, (void*)rl_addfd, (void*)rl_del, (void*)rl_addtimer, (void*)rl_del };
static struct { struct Steinberg_Linux_IRunLoopVtbl *v; } runloop = { &rlvt };

static Steinberg_tresult fr_qi(void *s, const Steinberg_TUID iid, void **o) {
    (void)s;
    if (!memcmp(iid, Steinberg_Linux_IRunLoop_iid, 16)) { *o = &runloop; return 0; }
    *o = NULL; return Steinberg_kNoInterface;
}
static Ed *resizing, *opened[64];
static Steinberg_tresult fr_resize(void *s, struct Steinberg_IPlugView *v, struct Steinberg_ViewRect *r) {
    (void)s;
    for (int i = 0; i < 64; i++) if (opened[i] && opened[i]->view == v) resizing = opened[i];
    if (resizing) {
        gtk_widget_set_size_request(resizing->area, r->right - r->left, r->bottom - r->top);
        gtk_window_resize(GTK_WINDOW(resizing->win), r->right - r->left, r->bottom - r->top);
    }
    v->lpVtbl->onSize(v, r); return 0;
}
static struct Steinberg_IPlugFrameVtbl frvt = { fr_qi, ref, ref, (void*)fr_resize };
static struct { struct Steinberg_IPlugFrameVtbl *v; } frame = { &frvt };

/* contesto host passato a factory, componente e controller */
static Steinberg_tresult hc_qi(void *s, const Steinberg_TUID iid, void **o) {
    if (!memcmp(iid, Steinberg_Linux_IRunLoop_iid, 16)) { *o = &runloop; return 0; }
    if (!memcmp(iid, Steinberg_FUnknown_iid, 16) || !memcmp(iid, Steinberg_Vst_IHostApplication_iid, 16)) { *o = s; return 0; }
    *o = NULL; return Steinberg_kNoInterface;
}
static Steinberg_tresult hc_name(void *s, Steinberg_char16 *name) {
    (void)s; const char *n = "openStudio"; int i = 0;
    do name[i] = n[i]; while (n[i++]);
    return 0;
}
/* IMessage + IAttributeList: canale processore <-> interfaccia */
typedef struct Attr { struct Attr *next; char *key; long long i; double f; void *data; unsigned size; } Attr;
typedef struct { struct Steinberg_Vst_IAttributeListVtbl *al; struct Steinberg_Vst_IMessageVtbl *mv; int refs; char *id; Attr *attrs; } Msg;
#define OF_MV(s) ((Msg*)((char*)(s) - offsetof(Msg, mv)))
static Attr *attr(Msg *m, const char *key, int make) {
    for (Attr *a = m->attrs; a; a = a->next) if (!strcmp(a->key, key)) return a;
    if (!make) return NULL;
    Attr *a = calloc(1, sizeof *a); a->key = strdup(key); a->next = m->attrs; return m->attrs = a;
}
static unsigned m_add(Msg *m) { return g_atomic_int_add(&m->refs, 1) + 1; }
static unsigned m_rel(Msg *m) {
    if (!g_atomic_int_dec_and_test(&m->refs)) return m->refs;
    for (Attr *a = m->attrs, *n; a; a = n) { n = a->next; free(a->key); free(a->data); free(a); }
    free(m->id); free(m); return 0;
}
static int a_qi(void *s, const char *iid, void **o) { (void)iid; m_add(s); *o = s; return 0; }
static int a_seti(Msg *m, const char *k, long long v) { attr(m, k, 1)->i = v; return 0; }
static int a_geti(Msg *m, const char *k, long long *v) { Attr *a = attr(m, k, 0); if (!a) return 1; *v = a->i; return 0; }
static int a_setf(Msg *m, const char *k, double v) { attr(m, k, 1)->f = v; return 0; }
static int a_getf(Msg *m, const char *k, double *v) { Attr *a = attr(m, k, 0); if (!a) return 1; *v = a->f; return 0; }
static int a_setb(Msg *m, const char *k, const void *d, unsigned n) {
    Attr *a = attr(m, k, 1); free(a->data); a->data = malloc(n ? n : 1); memcpy(a->data, d, n); a->size = n; return 0; }
static int a_getb(Msg *m, const char *k, const void **d, unsigned *n) { Attr *a = attr(m, k, 0); if (!a || !a->data) return 1; *d = a->data; *n = a->size; return 0; }
static int a_sets(Msg *m, const char *k, const Steinberg_char16 *v) { unsigned n = 0; while (v[n]) n++; return a_setb(m, k, v, (n + 1) * 2); }
static int a_gets(Msg *m, const char *k, Steinberg_char16 *v, unsigned bytes) {
    Attr *a = attr(m, k, 0); if (!a || !a->data || bytes < 2) return 1;
    memcpy(v, a->data, a->size < bytes ? a->size : bytes); v[bytes / 2 - 1] = 0; return 0; }
static struct Steinberg_Vst_IAttributeListVtbl alvt = { (void*)a_qi, (void*)m_add, (void*)m_rel, (void*)a_seti, (void*)a_geti,
    (void*)a_setf, (void*)a_getf, (void*)a_sets, (void*)a_gets, (void*)a_setb, (void*)a_getb };
static int mm_qi(void *s, const char *iid, void **o) { (void)iid; m_add(OF_MV(s)); *o = s; return 0; }
static unsigned mm_add(void *s) { return m_add(OF_MV(s)); }
static unsigned mm_rel(void *s) { return m_rel(OF_MV(s)); }
static const char *mm_id(void *s) { return OF_MV(s)->id; }
static void mm_setid(void *s, const char *id) { Msg *m = OF_MV(s); free(m->id); m->id = id ? strdup(id) : NULL; }
static void *mm_attrs(void *s) { return &OF_MV(s)->al; }
static struct Steinberg_Vst_IMessageVtbl msgvt = { (void*)mm_qi, (void*)mm_add, (void*)mm_rel, (void*)mm_id, (void*)mm_setid, (void*)mm_attrs };
static Steinberg_tresult hc_create(void *s, const char *cid, const char *iid, void **obj) {
    (void)s; (void)iid;
    int isMsg = !memcmp(cid, Steinberg_Vst_IMessage_iid, 16);
    if (!isMsg && memcmp(cid, Steinberg_Vst_IAttributeList_iid, 16)) { *obj = NULL; return Steinberg_kNoInterface; }
    Msg *m = calloc(1, sizeof *m); m->al = &alvt; m->mv = &msgvt; m->refs = 1;
    *obj = isMsg ? (void*)&m->mv : (void*)&m->al; return 0;
}
static struct Steinberg_Vst_IHostApplicationVtbl hcvt = { hc_qi, ref, ref, (void*)hc_name, (void*)hc_create };
static struct { struct Steinberg_Vst_IHostApplicationVtbl *v; } hostctx = { &hcvt };

static void *last_ed; static unsigned last_id; /* ultimo parametro toccato */
/* modifiche dalla GUI -> processore */
static Steinberg_tresult h_edit(void *s) { (void)s; return 0; }
static Steinberg_tresult h_perform(void *s, Steinberg_Vst_ParamID id, double v) {
    Ed *e = s; last_ed = e; last_id = id; ma_spinlock_lock(&e->plock);
    int i = 0; while (i < e->n && e->id[i] != id) i++;
    if (i < 64) { e->id[i] = id; e->val[i] = v; if (i == e->n) e->n++; }
    ma_spinlock_unlock(&e->plock); return 0;
}
static struct Steinberg_Vst_IComponentHandlerVtbl hvt = { qi, ref, ref, (void*)h_edit, (void*)h_perform, (void*)h_edit, (void*)h_edit };
#define FROM(s, m) ((Ed*)((char*)(s) - offsetof(Ed, m)))
static unsigned q_id(void *s) { return ((Queue*)s)->id; }
static int q_count(void *s) { (void)s; return 1; }
static int q_point(void *s, int i, int *off, double *v) { (void)i; *off = 0; *v = ((Queue*)s)->val; return 0; }
static int q_no(void) { return 1; }
static struct Steinberg_Vst_IParamValueQueueVtbl qvt = { qi, ref, ref, (void*)q_id, (void*)q_count, (void*)q_point, (void*)q_no };
static int p_count(void *s) { return FROM(s, pvt)->nq; }
static void *p_data(void *s, int i) { Ed *e = FROM(s, pvt); return i >= 0 && i < e->nq ? &e->q[i] : NULL; }
static void *p_add(void) { return NULL; }
static struct Steinberg_Vst_IParameterChangesVtbl pvt = { qi, ref, ref, (void*)p_count, (void*)p_data, (void*)p_add };
static void ed_feed(Ed *e, struct Steinberg_Vst_ProcessData *pd) {
    if (!e) return;
    ma_spinlock_lock(&e->plock);
    for (int i = 0; i < e->n; i++) e->q[i] = (Queue){ &qvt, e->id[i], e->val[i] };
    e->nq = e->n; e->n = 0;
    ma_spinlock_unlock(&e->plock);
    pd->inputParameterChanges = (void*)&e->pvt;
}

static void ed_link(Ed *e, int on) {
    struct Steinberg_Vst_IConnectionPoint *a = NULL, *b = NULL;
    e->comp->lpVtbl->queryInterface(e->comp, Steinberg_Vst_IConnectionPoint_iid, (void**)&a);
    e->ctl->lpVtbl->queryInterface(e->ctl, Steinberg_Vst_IConnectionPoint_iid, (void**)&b);
    if (a && b) {
        if (on) { a->lpVtbl->connect(a, b); b->lpVtbl->connect(b, a); }
        else { a->lpVtbl->disconnect(a, b); b->lpVtbl->disconnect(b, a); }
    }
    if (a) a->lpVtbl->release(a);
    if (b) b->lpVtbl->release(b);
}
static void ed_sync(Ed *e); /* in project.h */
static Ed *ed_new(struct Steinberg_Vst_IComponent *c, struct Steinberg_IPluginFactory *f) {
    Ed *e = calloc(1, sizeof *e);
    e->handler = &hvt; e->pvt = &pvt; e->comp = c;
    c->lpVtbl->queryInterface(c, Steinberg_Vst_IEditController_iid, (void**)&e->ctl);
    if (!e->ctl) {
        Steinberg_TUID cid;
        if (c->lpVtbl->getControllerClassId(c, cid) == 0 &&
            f->lpVtbl->createInstance(f, cid, Steinberg_Vst_IEditController_iid, (void**)&e->ctl) == 0 && e->ctl) {
            e->own = 1; e->ctl->lpVtbl->initialize(e->ctl, (void*)&hostctx);
        }
    }
    if (e->ctl) { ed_link(e, 1); e->ctl->lpVtbl->setComponentHandler(e->ctl, (void*)e); }
    return e;
}
static void ed_close(Ed *e) {
    if (!e->win) return;
    resizing = e;
    e->view->lpVtbl->removed(e->view); e->view->lpVtbl->setFrame(e->view, NULL); e->view->lpVtbl->release(e->view);
    for (int i = 0; i < 64; i++) if (opened[i] == e) opened[i] = NULL;
    gtk_widget_destroy(e->win); e->win = NULL; e->view = NULL; resizing = NULL;
}
static gboolean on_delete(GtkWidget *w, GdkEvent *ev, gpointer e) { (void)w; (void)ev; ed_close(e); return TRUE; }
static int ed_open(Ed *e, const char *title) {
    if (!e) { fprintf(stderr, "[gui] nessun plugin caricato in questo posto\n"); return 0; }
    if (!e->ctl) { fprintf(stderr, "[gui] il plugin non ha dato un controller\n"); return 0; }
    if (e->win) { gtk_window_present(GTK_WINDOW(e->win)); return 1; }
    struct Steinberg_IPlugView *v = e->ctl->lpVtbl->createView(e->ctl, "editor");
    if (!v) { fprintf(stderr, "[gui] createView non ha restituito una finestra\n"); return 0; }
    if (v->lpVtbl->isPlatformTypeSupported(v, "X11EmbedWindowID") != 0) { fprintf(stderr, "[gui] X11 non supportato dal plugin\n"); v->lpVtbl->release(v); return 0; }
    struct Steinberg_ViewRect r = {0, 0, 800, 600};
    e->view = v; e->win = gtk_window_new(GTK_WINDOW_TOPLEVEL); int xembed = getenv("DAW_XEMBED") != NULL;
    e->area = xembed ? gtk_socket_new() : gtk_drawing_area_new(); resizing = e;
    for (int i = 0; i < 64; i++) if (!opened[i]) { opened[i] = e; break; }
    v->lpVtbl->setFrame(v, (void*)&frame); v->lpVtbl->getSize(v, &r);
    gtk_window_set_title(GTK_WINDOW(e->win), title);
    gtk_widget_set_size_request(e->area, r.right - r.left, r.bottom - r.top);
    gtk_container_add(GTK_CONTAINER(e->win), e->area);
    g_signal_connect(e->win, "delete-event", G_CALLBACK(on_delete), e);
    gtk_widget_show_all(e->win);
    GdkWindow *gw = gtk_widget_get_window(e->area); gdk_window_ensure_native(gw); gdk_display_sync(gdk_display_get_default());
    if (v->lpVtbl->attached(v, (void*)(uintptr_t)(xembed ? gtk_socket_get_id(GTK_SOCKET(e->area)) : gdk_x11_window_get_xid(gw)), "X11EmbedWindowID") != 0) { fprintf(stderr, "[gui] attached fallito\n"); ed_close(e); return 0; }
    v->lpVtbl->onSize(v, &r);
    fprintf(stderr, "[gui] finestra aperta %dx%d\n", r.right - r.left, r.bottom - r.top);
    return 1;
}
static void ed_free(Ed *e) {
    if (!e) return;
    ed_close(e);
    if (e->ctl) {
        e->ctl->lpVtbl->setComponentHandler(e->ctl, NULL); ed_link(e, 0);
        if (e->own) e->ctl->lpVtbl->terminate(e->ctl);
        e->ctl->lpVtbl->release(e->ctl);
    }
    free(e);
}
