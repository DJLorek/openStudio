#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#include "vst3_c_api.h"
typedef struct Steinberg_Vst_Event Steinberg_Vst_Event;
typedef struct Steinberg_Vst_AudioBusBuffers Steinberg_Vst_AudioBusBuffers;
typedef struct Steinberg_Vst_ProcessData Steinberg_Vst_ProcessData;
typedef struct Steinberg_Vst_ProcessSetup Steinberg_Vst_ProcessSetup;
typedef struct Steinberg_Vst_BusInfo Steinberg_Vst_BusInfo;
typedef struct Steinberg_PClassInfo Steinberg_PClassInfo;
#include "webview/webview.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SSE2__) || defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif
#ifdef _WIN32
#include <windows.h>
#define DLOPEN(p) ((void*)LoadLibraryA(p))
#define DLSYM(h,n) ((void*)GetProcAddress((HMODULE)(h),n))
#define ARCH "x86_64-win"
#define EXT "vst3"
#else
#include <dlfcn.h>
#include <dirent.h>
#define DLOPEN(p) dlopen(p,RTLD_NOW)
#define DLSYM(h,n) dlsym(h,n)
#define ARCH "x86_64-linux"
#define EXT "so"
#endif
#define SLOTS 64
#define BLOCK 512
#define TRACKS 64
#define FX 10
#define QMAX 65536
#define VOICES 4096

/* IEventList implementata dall'host */
typedef struct { Steinberg_Vst_IEventListVtbl *lpVtbl; Steinberg_Vst_Event ev[128]; int n; } Events;
static Steinberg_tresult SMTG_STDMETHODCALLTYPE qi(void *s, const Steinberg_TUID i, void **o) { (void)s; (void)i; *o = NULL; return Steinberg_kNoInterface; }
static Steinberg_uint32 SMTG_STDMETHODCALLTYPE ref(void *s) { (void)s; return 1; }
static Steinberg_int32 SMTG_STDMETHODCALLTYPE count(void *s) { return ((Events*)s)->n; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE get(void *s, Steinberg_int32 i, Steinberg_Vst_Event *e) {
    Events *l = s; if (i < 0 || i >= l->n) return Steinberg_kResultFalse; *e = l->ev[i]; return Steinberg_kResultOk; }
static Steinberg_tresult SMTG_STDMETHODCALLTYPE add(void *s, Steinberg_Vst_Event *e) { (void)s; (void)e; return Steinberg_kResultFalse; }
static Steinberg_Vst_IEventListVtbl evtbl = { qi, ref, ref, count, get, add };

typedef struct { Steinberg_Vst_IComponent *comp; Steinberg_Vst_IAudioProcessor *proc; int chans; struct Ed *ed; int nin, nout, inch[8], outch[8]; } Plug;
typedef struct { int id; Plug p; float l, r; int track; Events ev; } Slot;
typedef struct { ma_uint64 at; int id, pitch, on; } Note;

static Slot slot[SLOTS]; static int nslots;
static Plug fx[TRACKS][FX]; static float tgain[TRACKS][2], tbus[TRACKS][2][BLOCK];
static Note q[QMAX]; static int nq;
static ma_uint64 now; static ma_spinlock lock;
static double rate; static webview_t view; static const char *defplug = "";

#include "editor.h"

static Slot *find(int id) {
    for (int i = 0; i < nslots; i++) if (slot[i].id == id) return &slot[i];
    if (nslots == SLOTS) return NULL;
    Slot *s = &slot[nslots]; s->id = id; s->l = s->r = 0.8f; s->ev.lpVtbl = &evtbl;
    nslots++; return s;
}

static double bpm = 128;
/* tutti i bus dichiarati dal plugin ricevono buffer validi; quelli extra sono a vuoto */
static void run(Plug *p, Events *ev, float in[2][BLOCK], float out[2][BLOCK], int n) {
    static float junk[2][8][BLOCK];
    float *jp[2][8], *ip[2] = { in ? in[0] : NULL, in ? in[1] : NULL }, *op[2] = { out[0], out[1] };
    struct Steinberg_Vst_AudioBusBuffers ib[8], ob[8];
    memset(junk, 0, sizeof junk); memset(ib, 0, sizeof ib); memset(ob, 0, sizeof ob);
    for (int k = 0; k < 2; k++) for (int h = 0; h < 8; h++) jp[k][h] = junk[k][h];
    for (int b = 0; b < 8; b++) {
        ib[b].numChannels = p->inch[b]; ob[b].numChannels = p->outch[b];
        ib[b].Steinberg_Vst_AudioBusBuffers_channelBuffers32 = b == 0 && in && p->inch[0] <= 2 ? ip : jp[0];
        ob[b].Steinberg_Vst_AudioBusBuffers_channelBuffers32 = b == 0 ? op : jp[1];
    }
    struct Steinberg_Vst_ProcessContext ctx; memset(&ctx, 0, sizeof ctx);
    ctx.state = (1 << 1) | (1 << 10) | (1 << 13); /* playing, tempo e metro validi */
    ctx.sampleRate = rate; ctx.projectTimeSamples = now; ctx.tempo = bpm;
    ctx.timeSigNumerator = ctx.timeSigDenominator = 4;
    struct Steinberg_Vst_ProcessData pd; memset(&pd, 0, sizeof pd);
    pd.processMode = Steinberg_Vst_ProcessModes_kRealtime;
    pd.symbolicSampleSize = Steinberg_Vst_SymbolicSampleSizes_kSample32;
    pd.numSamples = n; pd.processContext = &ctx;
    pd.numInputs = p->nin; pd.inputs = p->nin ? ib : NULL;
    pd.numOutputs = p->nout; pd.outputs = ob;
    pd.inputEvents = (Steinberg_Vst_IEventList*)ev;
    memset(out, 0, sizeof(float) * 2 * BLOCK);
    ed_feed(p->ed, &pd);
    p->proc->lpVtbl->process(p->proc, &pd);
    if (p->chans == 1) memcpy(out[1], out[0], sizeof out[1]);
}

/* quanti bus ha il plugin e con quanti canali */
static int buses(struct Steinberg_Vst_IComponent *c, int dir, int *ch) {
    int n = c->lpVtbl->getBusCount(c, Steinberg_Vst_MediaTypes_kAudio, dir); if (n > 8) n = 8;
    for (int b = 0; b < n; b++) {
        struct Steinberg_Vst_BusInfo info; memset(&info, 0, sizeof info);
        c->lpVtbl->getBusInfo(c, Steinberg_Vst_MediaTypes_kAudio, dir, b, &info);
        ch[b] = info.channelCount > 8 ? 8 : info.channelCount;
    }
    return n;
}

typedef struct { float *pcm; ma_uint64 frames; } Smp;
typedef struct { int on, smp, track; ma_uint64 at; double pos, end, speed; float l, r; } Voice;
static float peak[TRACKS]; /* picco per canale, per i misuratori */
static Smp smp[512]; static int nsmp; static Voice voice[VOICES];
static ma_device dev;

#define FADE 64 /* campioni di dissolvenza su inizio, fine e stop dei campioni: niente click */
/* guadagni realmente applicati (raggiungono il valore richiesto con una rampa, niente "zipper noise") */
static float a_tcur[TRACKS][2], a_scur[SLOTS][2];
static char a_tset[TRACKS], a_sset[SLOTS], a_used[TRACKS], a_dirty[TRACKS];

/* i numeri denormali fanno impennare la CPU (code di riverberi, filtri): li azzera la CPU stessa */
static inline void a_nodenormals(void) {
#if defined(__SSE2__) || defined(__x86_64__) || defined(_M_X64)
    _mm_setcsr(_mm_getcsr() | 0x8040);
#elif defined(__aarch64__)
    unsigned long long c; __asm__ volatile("mrs %0, fpcr" : "=r"(c)); c |= 1ull << 24; __asm__ volatile("msr fpcr, %0" :: "r"(c));
#endif
}
/* limitatore morbido sull'uscita: sotto 0.8 e' trasparente, sopra tende a 1.0 senza clippare di netto */
static inline float a_soft(float x) {
    if (!isfinite(x)) return 0;
    float a = fabsf(x);
    if (a <= 0.8f) return x;
    return copysignf(0.8f + 0.2f * tanhf((a - 0.8f) * 5.0f), x);
}
/* gli eventi VST3 vanno consegnati in ordine di tempo; a pari tempo prima i note-off */
static void a_sort(Events *e) {
    for (int i = 1; i < e->n; i++) {
        Steinberg_Vst_Event x = e->ev[i]; int j = i - 1;
        int xo = x.type == Steinberg_Vst_Event_EventTypes_kNoteOffEvent;
        while (j >= 0) {
            Steinberg_Vst_Event *y = &e->ev[j];
            int yo = y->type == Steinberg_Vst_Event_EventTypes_kNoteOffEvent;
            if (y->sampleOffset < x.sampleOffset || (y->sampleOffset == x.sampleOffset && (yo || !xo))) break;
            e->ev[j + 1] = *y; j--;
        }
        e->ev[j + 1] = x;
    }
}

static void audio(ma_device *d, void *out, const void *in, ma_uint32 frames) {
    (void)d; (void)in;
    a_nodenormals();
    float *mix = out; static float tmp[2][BLOCK]; static Events none = { &evtbl, {{0}}, 0 };
    ma_spinlock_lock(&lock);
    for (ma_uint32 done = 0; done < frames; ) {
        int n = frames - done > BLOCK ? BLOCK : (int)(frames - done);
        for (int i = 0; i < nslots; i++) slot[i].ev.n = 0;
        /* coda note: prima il test sul tempo (economico), poi la ricerca dello slot; le note consumate
           vengono tolte scambiandole con l'ultima, senza riscrivere tutta la coda a ogni blocco */
        for (int i = 0; i < nq; ) {
            Note x = q[i];
            if (x.at >= now + n) { i++; continue; }
            Slot *s = find(x.id);
            if (!s || s->ev.n == 128) { i++; continue; }
            Steinberg_Vst_Event *e = &s->ev.ev[s->ev.n++]; memset(e, 0, sizeof *e);
            e->sampleOffset = x.at > now ? (int)(x.at - now) : 0;
            if (x.on) {
                e->type = Steinberg_Vst_Event_EventTypes_kNoteOnEvent;
                e->Steinberg_Vst_Event_noteOn.pitch = (Steinberg_int16)x.pitch;
                e->Steinberg_Vst_Event_noteOn.velocity = 0.8f;
                e->Steinberg_Vst_Event_noteOn.noteId = -1;
            } else {
                e->type = Steinberg_Vst_Event_EventTypes_kNoteOffEvent;
                e->Steinberg_Vst_Event_noteOff.pitch = (Steinberg_int16)x.pitch;
                e->Steinberg_Vst_Event_noteOff.noteId = -1;
            }
            q[i] = q[--nq];
        }
        for (int i = 0; i < nslots; i++) if (slot[i].ev.n > 1) a_sort(&slot[i].ev);
        /* azzera solo i bus toccati nel blocco precedente, non tutti e 64 */
        for (int t = 0; t < TRACKS; t++) {
            if (a_dirty[t]) { memset(tbus[t], 0, sizeof tbus[t]); a_dirty[t] = 0; }
            a_used[t] = 0;
        }
        for (int i = 0; i < VOICES; i++) {
            Voice *v = &voice[i]; if (!v->on || v->at >= now + n) continue;
            const Smp *S = &smp[v->smp]; const float *pcm = S->pcm;
            int tr = (unsigned)v->track < TRACKS ? v->track : 0;
            int f0 = v->at > now ? (int)(v->at - now) : 0;
            double lim = v->end < (double)(S->frames - 1) ? v->end : (double)(S->frames - 1);
            double rem = v->speed > 0 ? (lim - v->pos) / v->speed : 1e18; /* campioni che mancano alla fine */
            float (*bus)[BLOCK] = tbus[tr];
            a_used[tr] = a_dirty[tr] = 1;
            for (int f = f0; f < n; f++) {
                ma_uint64 k = (ma_uint64)v->pos;
                if (v->pos >= v->end || k + 1 >= S->frames) { v->on = 0; break; }
                float a = (float)(v->pos - k), g = 1;
                ma_uint64 age = now + f - v->at;               /* dissolvenza in entrata */
                if (age < FADE) g = (float)age / FADE;
                double left = rem - (f - f0);                  /* ...e in uscita */
                if (left < FADE) g *= left > 0 ? (float)(left / FADE) : 0;
                bus[0][f] += (pcm[2*k] + a * (pcm[2*k+2] - pcm[2*k])) * v->l * g;
                bus[1][f] += (pcm[2*k+1] + a * (pcm[2*k+3] - pcm[2*k+1])) * v->r * g;
                v->pos += v->speed;
            }
        }
        for (int i = 0; i < nslots; i++) {
            Slot *s = &slot[i]; if (!s->p.proc) continue;
            int tr = (unsigned)s->track < TRACKS ? s->track : 0;
            if (!a_sset[i]) { a_scur[i][0] = s->l; a_scur[i][1] = s->r; a_sset[i] = 1; }
            run(&s->p, &s->ev, NULL, tmp, n);
            float gl = a_scur[i][0], gr = a_scur[i][1], dl = (s->l - gl) / n, dr = (s->r - gr) / n;
            a_used[tr] = a_dirty[tr] = 1;
            for (int f = 0; f < n; f++) {
                gl += dl; gr += dr;
                tbus[tr][0][f] += tmp[0][f] * gl;
                tbus[tr][1][f] += tmp[1][f] * gr;
            }
            a_scur[i][0] = s->l; a_scur[i][1] = s->r;
        }
        for (int k = 1; k <= TRACKS; k++) {
            int t = k % TRACKS; /* il master (0) per ultimo */
            int hasfx = 0; for (int j = 0; j < FX; j++) hasfx |= fx[t][j].proc != NULL;
            if (t && !a_used[t] && !hasfx) continue; /* traccia vuota e senza effetti: niente da fare */
            a_dirty[t] = 1;
            for (int j = 0; j < FX; j++) if (fx[t][j].proc) {
                run(&fx[t][j], &none, tbus[t], tmp, n);
                memcpy(tbus[t], tmp, sizeof tmp);
            }
            if (!a_tset[t]) { a_tcur[t][0] = tgain[t][0]; a_tcur[t][1] = tgain[t][1]; a_tset[t] = 1; }
            if (t) a_used[0] = a_dirty[0] = 1;
            for (int h = 0; h < 2; h++) {
                float g = a_tcur[t][h], tgt = tgain[t][h], st = (tgt - g) / n, pk = 0;
                for (int f = 0; f < n; f++) {
                    g += st;
                    float v = tbus[t][h][f]; if (!isfinite(v)) v = 0; /* un plugin che sbaglia non deve rovinare tutto */
                    v *= g;
                    float m = fabsf(v); if (m > pk) pk = m;
                    if (t) tbus[0][h][f] += v;
                    else mix[2*(done+f)+h] = a_soft(v);
                }
                if (pk > peak[t]) peak[t] = pk;
                a_tcur[t][h] = tgt;
            }
        }
        done += n; now += n;
    }
    ma_spinlock_unlock(&lock);
}

/* inizializza ogni modulo una volta sola */
static int first(void *h) {
    static void *seen[256]; static int n;
    for (int i = 0; i < n; i++) if (seen[i] == h) return 0;
    if (n < 256) seen[n++] = h;
    return 1;
}
static int load(const char *path, Plug *p) {
    char bin[2048]; const char *base = strrchr(path, '/'); base = base ? base + 1 : path;
    const char *dot = strrchr(base, '.'); int len = dot ? (int)(dot - base) : (int)strlen(base);
    snprintf(bin, sizeof bin, "%s/Contents/" ARCH "/%.*s." EXT, path, len, base);
    void *h = DLOPEN(bin); if (!h) h = DLOPEN(path); if (!h) return 0;
#ifdef _WIN32
    int (*entry)(void) = (int (*)(void))DLSYM(h, "InitDll"); if (entry && first(h)) entry();
#else
    int (*entry)(void*) = (int (*)(void*))DLSYM(h, "ModuleEntry"); if (entry && first(h)) entry(h);
#endif
    Steinberg_IPluginFactory *(*gf)(void) = (Steinberg_IPluginFactory *(*)(void))DLSYM(h, "GetPluginFactory");
    if (!gf) return 0;
    Steinberg_IPluginFactory *f = gf();
    struct Steinberg_IPluginFactory3 *f3 = NULL;
    f->lpVtbl->queryInterface(f, Steinberg_IPluginFactory3_iid, (void**)&f3);
    if (f3) { f3->lpVtbl->setHostContext(f3, (void*)&hostctx); f3->lpVtbl->release(f3); }
    for (int i = 0; i < f->lpVtbl->countClasses(f); i++) {
        Steinberg_PClassInfo ci;
        if (f->lpVtbl->getClassInfo(f, i, &ci) != Steinberg_kResultOk || strcmp(ci.category, "Audio Module Class")) continue;
        Steinberg_Vst_IComponent *c = NULL; Steinberg_Vst_IAudioProcessor *a = NULL;
        if (f->lpVtbl->createInstance(f, ci.cid, Steinberg_Vst_IComponent_iid, (void**)&c) != Steinberg_kResultOk) continue;
        c->lpVtbl->initialize(c, (void*)&hostctx);
        c->lpVtbl->queryInterface(c, Steinberg_Vst_IAudioProcessor_iid, (void**)&a);
        if (!a) continue;
        Steinberg_Vst_ProcessSetup st = { Steinberg_Vst_ProcessModes_kRealtime, Steinberg_Vst_SymbolicSampleSizes_kSample32, BLOCK, rate };
        a->lpVtbl->setupProcessing(a, &st);
        Steinberg_Vst_BusInfo info = {0};
        c->lpVtbl->getBusInfo(c, Steinberg_Vst_MediaTypes_kAudio, Steinberg_Vst_BusDirections_kOutput, 0, &info);
        if (info.channelCount < 1 || info.channelCount > 2) continue;
        c->lpVtbl->activateBus(c, Steinberg_Vst_MediaTypes_kEvent, Steinberg_Vst_BusDirections_kInput, 0, 1);
        c->lpVtbl->activateBus(c, Steinberg_Vst_MediaTypes_kAudio, Steinberg_Vst_BusDirections_kOutput, 0, 1);
        c->lpVtbl->activateBus(c, Steinberg_Vst_MediaTypes_kAudio, Steinberg_Vst_BusDirections_kInput, 0, 1);
        c->lpVtbl->setActive(c, 1); a->lpVtbl->setProcessing(a, 1);
        p->comp = c; p->proc = a; p->chans = info.channelCount;
        p->nin = buses(c, Steinberg_Vst_BusDirections_kInput, p->inch);
        p->nout = buses(c, Steinberg_Vst_BusDirections_kOutput, p->outch);
        p->ed = ed_new(c, f);
        ed_sync(p->ed);
        return 1;
    }
    return 0;
}

static void drop(Plug o) {
    if (!o.comp) return;
    ed_free(o.ed);
    o.proc->lpVtbl->setProcessing(o.proc, 0); o.comp->lpVtbl->setActive(o.comp, 0);
    o.proc->lpVtbl->release(o.proc); o.comp->lpVtbl->terminate(o.comp); o.comp->lpVtbl->release(o.comp);
}
/* path vuoto = scarica il plugin */
static int put(Plug *dst, const char *path) {
    Plug p = {0}; int ok = !*path || load(path, &p);
    ma_spinlock_lock(&lock);
    Plug old = *dst; *dst = p;
    ma_spinlock_unlock(&lock);
    drop(old);
    return ok;
}
static void jLoad(const char *seq, const char *req, void *arg) {
    (void)arg; int id, ok = 1; char path[1024] = "";
    if (sscanf(req, "[%d,\"%1023[^\"]", &id, path) >= 1) {
        ma_spinlock_lock(&lock); Slot *s = find(id); ma_spinlock_unlock(&lock);
        if (s) ok = put(&s->p, strcmp(path, "*") ? path : defplug);
    }
    webview_return(view, seq, 0, ok ? "true" : "false");
}
static void jFx(const char *seq, const char *req, void *arg) {
    (void)arg; int t, j, ok = 1; char path[1024] = "";
    if (sscanf(req, "[%d,%d,\"%1023[^\"]", &t, &j, path) >= 2 && t >= 0 && t < TRACKS && j >= 0 && j < FX)
        ok = put(&fx[t][j], path);
    webview_return(view, seq, 0, ok ? "true" : "false");
}
static void jTrack(const char *seq, const char *req, void *arg) {
    (void)arg; int t; float l, r;
    if (sscanf(req, "[%d,%f,%f]", &t, &l, &r) == 3 && t >= 0 && t < TRACKS) { tgain[t][0] = l; tgain[t][1] = r; }
    webview_return(view, seq, 0, "");
}
static char found[1 << 18]; static size_t flen;
static void scan(const char *dir, int depth) {
#ifndef _WIN32
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *e; char p[1024];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        size_t n = strlen(p);
        if (n > 5 && !strcmp(p + n - 5, ".vst3")) {
            if (!strpbrk(p, "\"\\") && flen + n + 5 < sizeof found)
                flen += snprintf(found + flen, sizeof found - flen, "%s\"%s\"", flen > 1 ? "," : "", p);
        } else if (depth < 4) scan(p, depth + 1);
    }
    closedir(d);
#else
    (void)dir; (void)depth;
#endif
}
static void jTempo(const char *seq, const char *req, void *arg) {
    (void)arg; double v; if (sscanf(req, "[%lf]", &v) == 1) bpm = v;
    webview_return(view, seq, 0, "");
}
static void jScan(const char *seq, const char *req, void *arg) {
    (void)arg; char in[1024] = "", dir[2048] = "";
    if (sscanf(req, "[\"%1023[^\"]", in) == 1) {
        const char *home = getenv("HOME");
        if (in[0] == '~' && home) snprintf(dir, sizeof dir, "%s%s", home, in + 1);
        else snprintf(dir, sizeof dir, "%s", in);
    }
    strcpy(found, "["); flen = 1;
    scan(dir, 0);
    strcpy(found + flen, "]");
    webview_return(view, seq, 0, found);
}
/* slot -1: strumento del canale id, altrimenti effetto della traccia id */
static void jGui(const char *seq, const char *req, void *arg) {
    (void)arg; int id, j; Ed *e = NULL;
    if (sscanf(req, "[%d,%d]", &id, &j) == 2) {
        if (j < 0) { for (int i = 0; i < nslots; i++) if (slot[i].id == id) e = slot[i].p.ed; }
        else if (id >= 0 && id < TRACKS && j < FX) e = fx[id][j].ed;
    }
    fprintf(stderr, "[gui] richiesta id=%s\n", req);
    webview_return(view, seq, 0, ed_open(e, "Plugin VST3") ? "true" : "false");
}
static void jNote(const char *seq, const char *req, void *arg) {
    (void)arg; int id, pitch; double delay, dur;
    if (sscanf(req, "[%d,%d,%lf,%lf]", &id, &pitch, &delay, &dur) == 4) {
        ma_spinlock_lock(&lock);
        if (nq + 2 <= QMAX) {
            if (!(delay > 0)) delay = 0;                     /* un ritardo negativo diventava un numero enorme */
            ma_uint64 at = now + (ma_uint64)(delay * rate), len = dur > 0 ? (ma_uint64)(dur * rate) : 0;
            q[nq++] = (Note){ at, id, pitch, 1 };
            q[nq++] = (Note){ at + (len ? len : 1), id, pitch, 0 };   /* il note-off segue sempre il note-on */
        }
        ma_spinlock_unlock(&lock);
    }
    webview_return(view, seq, 0, "");
}
static void jGain(const char *seq, const char *req, void *arg) {
    (void)arg; int id, t; float l, r;
    if (sscanf(req, "[%d,%f,%f,%d]", &id, &l, &r, &t) == 4 && t >= 0 && t < TRACKS) {
        ma_spinlock_lock(&lock);
        Slot *s = find(id); if (s) { s->l = l; s->r = r; s->track = t; }
        ma_spinlock_unlock(&lock);
    }
    webview_return(view, seq, 0, "");
}
static void jStop(const char *seq, const char *req, void *arg) {
    (void)req; (void)arg; int keep = 0;
    ma_spinlock_lock(&lock);
    for (int i = 0; i < nq; i++) if (!q[i].on) { q[i].at = now; q[keep++] = q[i]; }
    nq = keep;
    for (int i = 0; i < VOICES; i++) {                      /* niente taglio netto (click): sfuma in FADE campioni */
        Voice *v = &voice[i]; if (!v->on) continue;
        if (v->at > now || !(v->speed > 0)) { v->on = 0; continue; }
        double e = v->pos + v->speed * FADE; if (e < v->end) v->end = e;
    }
    ma_spinlock_unlock(&lock);
    webview_return(view, seq, 0, "");
}

#include "project.h"

static int x_error(Display *d, XErrorEvent *e) {
    (void)d; fprintf(stderr, "[x11] errore ignorato: codice %d, richiesta %d\n", e->error_code, e->request_code); return 0;
}

int main(int argc, char **argv) {
    XInitThreads();
    if (argc < 2) { puts("uso: daw /percorso/assoluto/ui.html [strumento.vst3]"); return 1; }
    if (argc > 2) defplug = argv[2];
    for (int t = 0; t < TRACKS; t++) tgain[t][0] = tgain[t][1] = 1;
    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32; cfg.playback.channels = 2;
    cfg.sampleRate = 48000; cfg.dataCallback = audio;
    cfg.periodSizeInFrames = 1024; cfg.periods = 3; /* ~64 ms: margine contro gli underrun (era ~10 ms) */
    if (ma_device_init(NULL, &cfg, &dev) != MA_SUCCESS) { puts("nessun dispositivo audio"); return 1; }
    rate = dev.sampleRate;
    gdk_set_allowed_backends("x11"); /* i VST3 Linux richiedono X11 */
    setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", 0); /* evita interfaccia lenta */
    view = webview_create(0, NULL);
    XSetErrorHandler(x_error); /* un errore X di un plugin non deve chiudere la DAW */
    webview_set_title(view, "openStudio"); webview_set_size(view, 1280, 800, WEBVIEW_HINT_NONE);
    webview_bind(view, "nLoad", jLoad, NULL); webview_bind(view, "nNote", jNote, NULL);
    webview_bind(view, "nGain", jGain, NULL); webview_bind(view, "nStop", jStop, NULL);
    webview_bind(view, "nFx", jFx, NULL); webview_bind(view, "nTrack", jTrack, NULL);
    webview_bind(view, "nScan", jScan, NULL);
    webview_bind(view, "nGui", jGui, NULL);
    webview_bind(view, "nTempo", jTempo, NULL);
    char url[2048]; snprintf(url, sizeof url, "file://%s%s", argv[1][0] == '/' ? "" : "/", argv[1]);
    bind_project();
    webview_navigate(view, url);
    ma_device_start(&dev);
    fputs("daw build 17 (con interfacce plugin)\n", stderr);
    webview_run(view);
    ma_device_uninit(&dev); webview_destroy(view);
    return 0;
}
