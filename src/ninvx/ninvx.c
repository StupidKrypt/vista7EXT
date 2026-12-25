/* ninvx.dll - ninput.dll (Interaction Context, Windows 8) for Windows Vista and 7.
 *
 * A program hands in what its pointers (mouse, pen, fingers) do and is told of gestures:
 * tap, double tap, right tap, hold, drag, manipulation (move, turn, pinch) with inertia,
 * cross-slide. Everything is computed from the POINTER_INFOs, nothing is asked of Windows.
 * Sources: Microsoft Learn, interactioncontext.h, and for what a gesture is and its values
 * "GestureRecognizer class" and "Manipulations and Inertia Overview". Numbers those pages
 * do not give are marked "ours". */
#include "../common/vx.h"
#include <interactioncontext.h>

#ifndef UINT_MAX
#define UINT_MAX 0xFFFFFFFFu                        /* WHEEL_PAGESCROLL */
#endif
/* what Wine's header does not have */
enum { INERTIA_PARAMETER_TRANSLATION_DECELERATION = 1, INERTIA_PARAMETER_TRANSLATION_DISPLACEMENT, INERTIA_PARAMETER_ROTATION_DECELERATION,
       INERTIA_PARAMETER_ROTATION_ANGLE, INERTIA_PARAMETER_EXPANSION_DECELERATION, INERTIA_PARAMETER_EXPANSION_EXPANSION };
enum { MOUSE_WHEEL_PARAMETER_CHAR_TRANSLATION_X = 1, MOUSE_WHEEL_PARAMETER_CHAR_TRANSLATION_Y, MOUSE_WHEEL_PARAMETER_DELTA_SCALE,
       MOUSE_WHEEL_PARAMETER_DELTA_ROTATION, MOUSE_WHEEL_PARAMETER_PAGE_TRANSLATION_X, MOUSE_WHEEL_PARAMETER_PAGE_TRANSLATION_Y };

#define EXACT INTERACTION_CONFIGURATION_FLAG_MANIPULATION_EXACT
#define F(x) INTERACTION_CONFIGURATION_FLAG_##x
#define UNSET 3.402823466e+38f                      /* INERTIA_PARAMETER_INVALID_VALUE: the system's setting */
#define MAX_CONTACTS 16
#define HISTORY 16
#define PI 3.14159265358979323846

typedef struct { UINT32 id; POINTER_INPUT_TYPE type; UINT32 flags; double x, y, ox, oy, sx, sy; } contact;
typedef struct { double x, y, scale, expansion, rotation; } change;
typedef struct { double t; change c; } moment;

typedef struct context {
    struct context *next;
    UINT_PTR timer;
    INTERACTION_CONTEXT_OUTPUT_CALLBACK tell;
    void *data;
    UINT32 units, feedback, filter;                 /* properties 1, 2, 3 */
    UINT32 set[7], now[7];                          /* the configuration; the one this interaction began with */
    float inertia[7], wheel[7], cross[4];
    double pivot_x, pivot_y, pivot_radius;
    UINT32 *ids, nids;                              /* the pointers that count, when filtered */
    POINTER_INFO *buf;
    UINT32 nbuf, room;
    /* the interaction */
    contact c[MAX_CONTACTS];
    UINT32 n, most;                                 /* contacts now, and at most */
    POINTER_INPUT_TYPE type;
    BOOL moved, holding, held, manip, drag, slide, second, coasting;
    UINT32 slide_flags, rails;
    double start, x, y;                             /* its first contact's time; where it is */
    double slide_x, slide_y;
    change pending, total, since;                   /* before it counts as movement; all; since the last output */
    change raw;                                     /* what the contacts did, for the speed */
    moment past[HISTORY];
    UINT32 npast;
    double tap_time, tap_x, tap_y;                  /* the last single tap, for a double one */
    DWORD tap_tick;
    BOOL tapped;
    /* inertia */
    double t0, vx, vy, ve, vr, span, decel_t, decel_e, decel_r;
    change from;
    int calling;
} context;

static SRWLOCK g_lock = SRWLOCK_INIT;               /* the list, for the timer */
static context *g_all;

/* ---- arithmetic (no C library) ----------------------------------------------------------- */
static double root(double x) { __asm__("fsqrt" : "+t"(x)); return x; }
static double angle(double y, double x) { __asm__("fpatan" : "+t"(x) : "u"(y) : "st(1)"); return x; }
static double positive(double x) { return x < 0 ? -x : x; }
static double length(double x, double y) { return root(x * x + y * y); }
static double wrap(double a) { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; }
static const change none = { 0, 0, 1, 0, 0 };
static void add(change *to, const change *c)
{
    to->x += c->x; to->y += c->y; to->scale *= c->scale; to->expansion += c->expansion; to->rotation += c->rotation;
}

static double clock_ms(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
static double time_of(const POINTER_INFO *p)
{
    LARGE_INTEGER f;
    if (!p->PerformanceCount) return p->dwTime;
    QueryPerformanceFrequency(&f);
    return (double)(LONGLONG)p->PerformanceCount * 1000.0 / (double)f.QuadPart;
}

/* one DIP (1/96 inch) in the program's units */
static double dip(const context *c)
{
    HDC dc;
    int dpi;
    if (!c->units) return 2540.0 / 96;
    dc = GetDC(NULL);
    dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(NULL, dc);
    return dpi / 96.0;
}
/* how far a contact may stray and still tap: a mouse what a drag needs, a finger 2.7 mm */
static double slack(const context *c, POINTER_INPUT_TYPE type)
{
    if (type == PT_MOUSE) return c->units ? GetSystemMetrics(SM_CXDRAG) : GetSystemMetrics(SM_CXDRAG) * dip(c);
    return 2.7 / 25.4 * 96 * dip(c);
}
#define HOLD_MS 500.0                               /* ours; UWP's "press and hold" is about this long */

/* ---- the configuration: "all manipulations enabled" alone means each of them --------------- */
static UINT32 parts(UINT32 flags)
{
    const UINT32 each = F(MANIPULATION_TRANSLATION_X) | F(MANIPULATION_TRANSLATION_Y) | F(MANIPULATION_ROTATION) | F(MANIPULATION_SCALING);
    if (!(flags & F(MANIPULATION))) return 0;
    return flags & each ? flags : flags | each;
}

/* ---- output ------------------------------------------------------------------------------- */
static void say(context *c, INTERACTION_ID id, UINT32 flags, double x, double y, INTERACTION_CONTEXT_OUTPUT *o)
{
    if (!c->tell) return;
    o->interactionId = id;
    o->interactionFlags = flags;
    o->inputType = c->type;
    o->x = (float)x;
    o->y = (float)y;
    c->calling++;
    c->tell(c->data, o);
    c->calling--;
}
static void say_plain(context *c, INTERACTION_ID id, UINT32 flags, double x, double y, UINT32 arg)
{
    INTERACTION_CONTEXT_OUTPUT o;
    vx_memset(&o, 0, sizeof(o));
    o.arguments.tap.count = arg;                    /* (crossSlide.flags is in the same place) */
    say(c, id, flags, x, y, &o);
}
static void put(MANIPULATION_TRANSFORM *to, const change *c)
{
    to->translationX = (float)c->x; to->translationY = (float)c->y;
    to->scale = (float)c->scale; to->expansion = (float)c->expansion; to->rotation = (float)c->rotation;
}
static void velocity(context *c, double *vx, double *vy, double *ve, double *vr)
{
    const moment *a, *b = &c->past[(c->npast - 1) % HISTORY];
    UINT32 i, p = parts(c->now[INTERACTION_ID_MANIPULATION]);
    double t;
    *vx = *vy = *ve = *vr = 0;
    if (c->npast < 2) return;
    /* over the last tenth of a second (ours) */
    for (a = b, i = 2; i <= c->npast && i <= HISTORY; i++) {
        const moment *m = &c->past[(c->npast - i) % HISTORY];
        if (b->t - m->t > 100) break;
        a = m;
    }
    if ((t = b->t - a->t) <= 0) return;
    *vx = (b->c.x - a->c.x) / t; *vy = (b->c.y - a->c.y) / t;
    *ve = (b->c.expansion - a->c.expansion) / t; *vr = (b->c.rotation - a->c.rotation) / t;
    if (!(p & F(MANIPULATION_TRANSLATION_X)) || (c->rails & 0x100)) *vx = 0;
    if (!(p & F(MANIPULATION_TRANSLATION_Y)) || c->rails == MANIPULATION_RAILS_STATE_RAILED) *vy = 0;
    if (!(p & F(MANIPULATION_SCALING))) *ve = 0;
    if (!(p & F(MANIPULATION_ROTATION))) *vr = 0;
}
static void remember(context *c, double t)
{
    moment *m = &c->past[c->npast++ % HISTORY];
    m->t = t;
    m->c = c->raw;
    if (c->npast >= 0x40000000) c->npast -= 0x20000000;
}
static void say_manip(context *c, UINT32 flags, double vx, double vy, double ve, double vr)
{
    INTERACTION_CONTEXT_OUTPUT o;
    vx_memset(&o, 0, sizeof(o));
    put(&o.arguments.manipulation.delta, &c->since);
    put(&o.arguments.manipulation.cumulative, &c->total);
    o.arguments.manipulation.veolcity.velocityX = (float)vx;
    o.arguments.manipulation.veolcity.velocityY = (float)vy;
    o.arguments.manipulation.veolcity.velocityExpansion = (float)ve;
    o.arguments.manipulation.veolcity.velocityAngular = (float)vr;
    o.arguments.manipulation.railsState = c->rails & 0xFF;
    c->since = none;
    say(c, INTERACTION_ID_MANIPULATION, flags, c->x, c->y, &o);
}

static BOOL wants_hold(const context *c)
{
    if (c->type == PT_MOUSE) return (c->now[INTERACTION_ID_HOLD] & F(HOLD_MOUSE)) != 0;
    return (c->now[INTERACTION_ID_HOLD] & F(HOLD)) != 0;
}

/* ---- hold: the timer of the program's thread --------------------------------------------- */
static void timer_off(context *c) { if (c->timer) { KillTimer(NULL, c->timer); c->timer = 0; } }
static void hold_begins(context *c)
{
    timer_off(c);
    if (c->held || c->moved || c->second || c->n != 1 || c->most != 1) return;
    c->held = TRUE;
    if (wants_hold(c)) { c->holding = TRUE; say_plain(c, INTERACTION_ID_HOLD, INTERACTION_FLAG_BEGIN, c->x, c->y, 0); }
}
static void CALLBACK on_timer(HWND w, UINT msg, UINT_PTR id, DWORD time)
{
    context *c;
    AcquireSRWLockShared(&g_lock);
    for (c = g_all; c && c->timer != id; c = c->next) ;
    ReleaseSRWLockShared(&g_lock);                  /* (its thread is this one: it cannot go meanwhile) */
    if (c) hold_begins(c);
    else KillTimer(NULL, id);
}

/* ---- inertia ------------------------------------------------------------------------------- */
/* path after t ms at a speed v that shrinks by a each ms; *on while it still moves */
static double path(double v, double a, double t, BOOL *on)
{
    double s = positive(v), end = s / a;
    if (t >= end) t = end;
    else *on = TRUE;
    s = s * t - a * t * t / 2;
    return v < 0 ? -s : s;
}
static double decel(const context *c, int which, double v, double unit, double system)
{
    if (c->inertia[which + 1] != UNSET && c->inertia[which + 1] > 0) return v * v / (2 * c->inertia[which + 1] * unit);     /* ... until it has gone this far */
    if (c->inertia[which] != UNSET && c->inertia[which] > 0) return c->inertia[which] * unit;
    return system * unit;
}
static BOOL coast(context *c)
{
    UINT32 p = parts(c->now[INTERACTION_ID_MANIPULATION]);
    double unit = dip(c), v;
    velocity(c, &c->vx, &c->vy, &c->ve, &c->vr);
    if (!(p & F(MANIPULATION_TRANSLATION_INERTIA))) c->vx = c->vy = 0;
    if (!(p & F(MANIPULATION_ROTATION_INERTIA))) c->vr = 0;
    if (!(p & F(MANIPULATION_SCALING_INERTIA)) || c->span <= 0) c->ve = 0;
    v = length(c->vx, c->vy);
    /* the system's: 10 inches/s2 = 0.00096 DIP/ms2, and 720 degrees/s2 (the overview's example) */
    c->decel_t = decel(c, INERTIA_PARAMETER_TRANSLATION_DECELERATION, v, unit, 0.00096);
    c->decel_e = decel(c, INERTIA_PARAMETER_EXPANSION_DECELERATION, c->ve, unit, 0.00096);
    c->decel_r = decel(c, INERTIA_PARAMETER_ROTATION_DECELERATION, c->vr, 1, 720 * PI / 180 / 1e6);
    if (v <= 0 || v * v / (2 * c->decel_t) < unit) c->vx = c->vy = 0;              /* less than a DIP */
    if (c->ve * c->ve <= 2 * c->decel_e * unit) c->ve = 0;
    if (c->vr * c->vr <= 2 * c->decel_r * 0.01) c->vr = 0;
    if (c->vx == 0 && c->vy == 0 && c->ve == 0 && c->vr == 0) return FALSE;
    c->coasting = TRUE;
    c->t0 = clock_ms();
    c->from = c->total;
    say_manip(c, INTERACTION_FLAG_INERTIA, c->vx, c->vy, c->ve, c->vr);
    return TRUE;
}
static void coast_on(context *c)
{
    double t = clock_ms() - c->t0, v = length(c->vx, c->vy), s, left;
    change now = c->from;
    BOOL on = FALSE;
    if (v > 0) { s = path(v, c->decel_t, t, &on); now.x += s * c->vx / v; now.y += s * c->vy / v; }
    if (c->ve != 0) {
        s = path(c->ve, c->decel_e, t, &on);
        if (c->span + s < 1) s = 1 - c->span;
        now.expansion += s;
        now.scale *= (c->span + s) / c->span;
    }
    if (c->vr != 0) now.rotation += path(c->vr, c->decel_r, t, &on);
    c->since.x = now.x - c->total.x; c->since.y = now.y - c->total.y;
    c->since.expansion = now.expansion - c->total.expansion; c->since.scale = now.scale / c->total.scale;
    c->since.rotation = now.rotation - c->total.rotation;
    c->x += c->since.x; c->y += c->since.y;
    c->total = now;
    left = v > 0 && v > c->decel_t * t ? (v - c->decel_t * t) / v : 0;
    if (!on) c->coasting = c->manip = FALSE;
    say_manip(c, INTERACTION_FLAG_INERTIA | (on ? 0 : INTERACTION_FLAG_END), c->vx * left, c->vy * left,
              on && c->ve != 0 && positive(c->ve) > c->decel_e * t ? c->ve - (c->ve < 0 ? -1 : 1) * c->decel_e * t : 0,
              on && c->vr != 0 && positive(c->vr) > c->decel_r * t ? c->vr - (c->vr < 0 ? -1 : 1) * c->decel_r * t : 0);
}

/* ---- the interaction ------------------------------------------------------------------------ */
static void forget(context *c)
{
    timer_off(c);
    c->n = c->most = 0;
    c->moved = c->holding = c->held = c->manip = c->drag = c->slide = c->second = c->coasting = FALSE;
    c->slide_flags = c->rails = 0;
    c->pending = c->total = c->since = c->raw = none;
    c->npast = 0;
}
/* what is under way ends, and is said to */
static void cancel(context *c)
{
    const UINT32 f = INTERACTION_FLAG_END | INTERACTION_FLAG_CANCEL;
    BOOL holding = c->holding, drag = c->drag, slide = c->slide, manip = c->manip, coasting = c->coasting;
    c->holding = c->drag = c->slide = c->manip = c->coasting = FALSE;
    if (holding) say_plain(c, INTERACTION_ID_HOLD, f, c->x, c->y, 0);
    if (drag) say_plain(c, INTERACTION_ID_DRAG, f, c->x, c->y, 0);
    if (slide) say_plain(c, INTERACTION_ID_CROSS_SLIDE, f, c->x, c->y, c->slide_flags);
    if (manip) say_manip(c, f | (coasting ? INTERACTION_FLAG_INERTIA : 0), 0, 0, 0, 0);
    forget(c);
}

static contact *of(context *c, UINT32 id)
{
    UINT32 i;
    for (i = 0; i < c->n; i++) if (c->c[i].id == id) return &c->c[i];
    return NULL;
}
static void middle(const context *c, BOOL old, double *x, double *y, double *span)
{
    UINT32 i;
    *x = *y = *span = 0;
    for (i = 0; i < c->n; i++) { *x += old ? c->c[i].ox : c->c[i].x; *y += old ? c->c[i].oy : c->c[i].y; }
    *x /= c->n; *y /= c->n;
    for (i = 0; i < c->n; i++) *span += length((old ? c->c[i].ox : c->c[i].x) - *x, (old ? c->c[i].oy : c->c[i].y) - *y);
    *span = *span * 2 / c->n;                       /* for two fingers their distance */
}
static void settle(context *c)
{
    UINT32 i;
    double span;
    for (i = 0; i < c->n; i++) { c->c[i].ox = c->c[i].x; c->c[i].oy = c->c[i].y; }
    if (c->n) { middle(c, FALSE, &c->x, &c->y, &span); if (c->n > 1) c->span = span; }
}

static UINT32 slide_state(const context *c)
{
    UINT32 f = c->now[INTERACTION_ID_CROSS_SLIDE];
    double d = positive(f & F(CROSS_SLIDE_HORIZONTAL) ? c->x - c->slide_x : c->y - c->slide_y) / dip(c);
    if ((f & F(CROSS_SLIDE_REARRANGE)) && d >= c->cross[3]) return CROSS_SLIDE_FLAGS_REARRANGE;
    if ((f & F(CROSS_SLIDE_SPEED_BUMP)) && d >= c->cross[1] && d < c->cross[2]) return CROSS_SLIDE_FLAGS_SPEED_BUMP;
    if ((f & F(CROSS_SLIDE_SELECT)) && d >= c->cross[0]) return CROSS_SLIDE_FLAGS_SELECT;
    return CROSS_SLIDE_FLAGS_NONE;
}

/* the contacts moved from (ox, oy) to (x, y) in one frame */
static void move(context *c, double t)
{
    UINT32 i, p = parts(c->now[INTERACTION_ID_MANIPULATION]);
    double x0, y0, s0, x1, y1, s1, lim = slack(c, c->type), d, vx, vy, ve, vr;
    change step = none;
    BOOL still = TRUE;
    for (i = 0; i < c->n; i++) {
        if (c->c[i].x != c->c[i].ox || c->c[i].y != c->c[i].oy) still = FALSE;
        if (length(c->c[i].x - c->c[i].sx, c->c[i].y - c->c[i].sy) > lim) c->moved = TRUE;
    }
    if (!c->held && !c->moved && c->n == 1 && !c->second && c->timer && t - c->start >= HOLD_MS) hold_begins(c);
    if (still || c->second) { settle(c); remember(c, t); return; }
    middle(c, TRUE, &x0, &y0, &s0);
    middle(c, FALSE, &x1, &y1, &s1);
    step.x = x1 - x0; step.y = y1 - y0;
    if (c->n > 1 && s0 > 0 && s1 > 0) {
        double turn = 0;
        step.expansion = s1 - s0;
        step.scale = s1 / s0;
        for (i = 0; i < c->n; i++) turn += wrap(angle(c->c[i].y - y1, c->c[i].x - x1) - angle(c->c[i].oy - y0, c->c[i].ox - x0));
        step.rotation = turn / c->n;
    } else if (c->n == 1 && c->pivot_radius > 0) {
        /* one finger turns the thing about its pivot; near the pivot, less */
        d = length(x0 - c->pivot_x, y0 - c->pivot_y);
        step.rotation = wrap(angle(y1 - c->pivot_y, x1 - c->pivot_x) - angle(y0 - c->pivot_y, x0 - c->pivot_x));
        if (d < c->pivot_radius) step.rotation *= d / c->pivot_radius;
    }
    settle(c);
    add(&c->raw, &step);
    remember(c, t);
    if (!c->moved && !c->manip && !c->drag && !c->slide && positive(c->pending.expansion + step.expansion) <= lim) { add(&c->pending, &step); return; }
    c->moved = TRUE;
    timer_off(c);
    if (c->holding) { c->holding = FALSE; say_plain(c, INTERACTION_ID_HOLD, INTERACTION_FLAG_END | INTERACTION_FLAG_CANCEL, c->x, c->y, 0); }

    if (c->drag) { say_plain(c, INTERACTION_ID_DRAG, 0, c->x, c->y, 0); return; }
    if (c->slide) { c->slide_flags = slide_state(c); say_plain(c, INTERACTION_ID_CROSS_SLIDE, 0, c->x, c->y, c->slide_flags); return; }
    if (!c->manip) {
        change all = c->pending;
        UINT32 cs = c->now[INTERACTION_ID_CROSS_SLIDE];
        add(&all, &step);
        if ((c->now[INTERACTION_ID_DRAG] & F(DRAG)) && c->type != PT_TOUCH && c->n == 1) {
            c->drag = TRUE;
            say_plain(c, INTERACTION_ID_DRAG, INTERACTION_FLAG_BEGIN, c->x, c->y, 0);
            return;
        }
        if ((cs & F(CROSS_SLIDE)) && c->type == PT_TOUCH && c->n == 1 &&
            (cs & F(CROSS_SLIDE_HORIZONTAL) ? positive(all.x) > positive(all.y) : positive(all.y) > positive(all.x))) {
            d = length(all.x, all.y);
            c->slide_x = c->c[0].sx; c->slide_y = c->c[0].sy;
            if (!(cs & F(CROSS_SLIDE_EXACT)) && d > lim) { c->slide_x += all.x * lim / d; c->slide_y += all.y * lim / d; }
            c->slide = TRUE;
            c->slide_flags = slide_state(c);
            say_plain(c, INTERACTION_ID_CROSS_SLIDE, INTERACTION_FLAG_BEGIN, c->x, c->y, c->slide_flags);
            return;
        }
        if (!p) return;
        /* rails: within 22.5 degrees of an axis that has one (ours) the other axis stands still */
        c->rails = MANIPULATION_RAILS_STATE_UNDECIDED;
        if (p & (F(MANIPULATION_RAILS_X) | F(MANIPULATION_RAILS_Y))) {
            double ax = positive(all.x), ay = positive(all.y);
            c->rails = MANIPULATION_RAILS_STATE_FREE;
            if (c->n == 1 && (((p & F(MANIPULATION_RAILS_X)) && ay < 0.4142 * ax) || ((p & F(MANIPULATION_RAILS_Y)) && ax < 0.4142 * ay))) c->rails = MANIPULATION_RAILS_STATE_RAILED + (ay > ax ? 0x100 : 0);
        }
        c->manip = TRUE;
        c->pending = none;
        if (!(p & EXACT)) {
            /* what it took to call it a movement is not part of it */
            d = length(all.x, all.y);
            if (d > lim) { all.x -= all.x * lim / d; all.y -= all.y * lim / d; } else all.x = all.y = 0;
            all.scale = 1; all.expansion = all.rotation = 0;
        }
        step = all;
        i = INTERACTION_FLAG_BEGIN;
    } else i = 0;
    if (!(p & F(MANIPULATION_TRANSLATION_X)) || (c->rails & 0x100)) step.x = 0;
    if (!(p & F(MANIPULATION_TRANSLATION_Y)) || c->rails == MANIPULATION_RAILS_STATE_RAILED) step.y = 0;
    if (!(p & F(MANIPULATION_ROTATION))) step.rotation = 0;
    if (!(p & F(MANIPULATION_SCALING))) { step.scale = 1; step.expansion = 0; }
    add(&c->since, &step);
    add(&c->total, &step);
    if (!i && c->since.x == 0 && c->since.y == 0 && c->since.rotation == 0 && c->since.expansion == 0 && c->since.scale == 1) return;
    velocity(c, &vx, &vy, &ve, &vr);
    say_manip(c, i, vx, vy, ve, vr);
}

static void down(context *c, const POINTER_INFO *p, double x, double y, double t)
{
    contact *k;
    if (!c->n) {
        if (c->coasting) { c->coasting = c->manip = FALSE; say_manip(c, INTERACTION_FLAG_INERTIA | INTERACTION_FLAG_END, 0, 0, 0, 0); }
        forget(c);
        vx_memcpy(c->now, c->set, sizeof(c->now));  /* "applied only to new interactions" */
        c->start = t;
        c->type = p->pointerType;
        c->second = (p->pointerFlags & POINTER_FLAG_SECONDBUTTON) != 0;
        remember(c, t);
    }
    if (c->n == MAX_CONTACTS) return;
    k = &c->c[c->n++];
    k->id = p->pointerId; k->type = p->pointerType; k->flags = p->pointerFlags;
    k->x = k->ox = k->sx = x; k->y = k->oy = k->sy = y;
    if (c->n > c->most) c->most = c->n;
    settle(c);
    if (c->n > 1) {
        timer_off(c);
        if (c->holding) { c->holding = FALSE; say_plain(c, INTERACTION_ID_HOLD, INTERACTION_FLAG_END | INTERACTION_FLAG_CANCEL, c->x, c->y, 0); }
        if (c->slide) { c->slide = FALSE; say_plain(c, INTERACTION_ID_CROSS_SLIDE, INTERACTION_FLAG_END | INTERACTION_FLAG_CANCEL, c->x, c->y, c->slide_flags); }
    } else if (!c->second && (wants_hold(c) || (c->type != PT_MOUSE && (c->now[INTERACTION_ID_SECONDARY_TAP] & F(SECONDARY_TAP)))))
        c->timer = SetTimer(NULL, 0, (UINT)HOLD_MS, on_timer);
}

static void up(context *c, contact *k, double t)
{
    double x = c->x, y = c->y;
    *k = c->c[--c->n];
    if (c->n) { settle(c); return; }
    timer_off(c);
    c->x = x; c->y = y;
    if (c->holding) { c->holding = FALSE; say_plain(c, INTERACTION_ID_HOLD, INTERACTION_FLAG_END, x, y, 0); }
    if (c->drag) { c->drag = FALSE; say_plain(c, INTERACTION_ID_DRAG, INTERACTION_FLAG_END, x, y, 0); }
    if (c->slide) { c->slide = FALSE; say_plain(c, INTERACTION_ID_CROSS_SLIDE, INTERACTION_FLAG_END, x, y, c->slide_flags); }
    if (c->manip) {
        if (!coast(c)) { c->manip = FALSE; say_manip(c, INTERACTION_FLAG_END, 0, 0, 0, 0); }
        return;
    }
    if (c->moved || c->most != 1) return;
    if (c->second || c->held) {
        if (c->now[INTERACTION_ID_SECONDARY_TAP] & F(SECONDARY_TAP)) say_plain(c, INTERACTION_ID_SECONDARY_TAP, 0, x, y, 0);
        return;
    }
    if (!(c->now[INTERACTION_ID_TAP] & (F(TAP) | F(TAP_DOUBLE)))) return;
    if ((c->now[INTERACTION_ID_TAP] & F(TAP_DOUBLE)) && c->tapped && c->start - c->tap_time <= GetDoubleClickTime() &&
        length(x - c->tap_x, y - c->tap_y) <= 2 * slack(c, c->type) + GetSystemMetrics(SM_CXDOUBLECLK) * dip(c)) {
        c->tapped = FALSE;
        say_plain(c, INTERACTION_ID_TAP, 0, x, y, 2);
        return;
    }
    c->tapped = (c->now[INTERACTION_ID_TAP] & F(TAP_DOUBLE)) != 0;
    c->tap_time = t; c->tap_x = x; c->tap_y = y; c->tap_tick = GetTickCount();
    if (c->now[INTERACTION_ID_TAP] & F(TAP)) say_plain(c, INTERACTION_ID_TAP, 0, x, y, 1);
}

/* the wheel moves the page; with Shift sideways, with Ctrl it zooms, with both it turns */
static void wheel(context *c, const POINTER_INFO *p, double x, double y)
{
    double notches = p->InputData / 120.0, scale = 1;
    BOOL across = (p->pointerFlags & POINTER_FLAG_HWHEEL) != 0, zoom = (p->dwKeyStates & POINTER_MOD_CTRL) != 0, shift = (p->dwKeyStates & POINTER_MOD_SHIFT) != 0;
    UINT32 f = parts(c->set[INTERACTION_ID_MANIPULATION]);
    UINT per = 3;
    change step = none;
    int i;
    if (c->n || !f) return;
    if (c->coasting) { c->coasting = c->manip = FALSE; say_manip(c, INTERACTION_FLAG_INERTIA | INTERACTION_FLAG_END, 0, 0, 0, 0); }
    if (zoom && shift) { if (f & F(MANIPULATION_ROTATION)) step.rotation = notches * c->wheel[MOUSE_WHEEL_PARAMETER_DELTA_ROTATION]; }
    else if (zoom) {
        if ((f & F(MANIPULATION_SCALING)) && c->wheel[MOUSE_WHEEL_PARAMETER_DELTA_SCALE] > 0) {
            for (i = 0; i < 32 && i < positive(notches); i++) scale *= c->wheel[MOUSE_WHEEL_PARAMETER_DELTA_SCALE];
            step.scale = notches < 0 ? 1 / scale : scale;
        }
    } else {
        if (shift) across = TRUE;
        SystemParametersInfoW(across ? SPI_GETWHEELSCROLLCHARS : SPI_GETWHEELSCROLLLINES, 0, &per, 0);
        if (across) { if (f & F(MANIPULATION_TRANSLATION_X)) step.x = (p->pointerFlags & POINTER_FLAG_HWHEEL ? -1 : 1) * notches * (per == WHEEL_PAGESCROLL ? c->wheel[MOUSE_WHEEL_PARAMETER_PAGE_TRANSLATION_X] : per * c->wheel[MOUSE_WHEEL_PARAMETER_CHAR_TRANSLATION_X]); }
        else if (f & F(MANIPULATION_TRANSLATION_Y)) step.y = notches * (per == WHEEL_PAGESCROLL ? c->wheel[MOUSE_WHEEL_PARAMETER_PAGE_TRANSLATION_Y] : per * c->wheel[MOUSE_WHEEL_PARAMETER_CHAR_TRANSLATION_Y]);
    }
    if (step.x == 0 && step.y == 0 && step.scale == 1 && step.rotation == 0) return;
    forget(c);
    c->type = p->pointerType;
    c->x = x; c->y = y;
    c->manip = TRUE;
    say_manip(c, INTERACTION_FLAG_BEGIN, 0, 0, 0, 0);
    if (!c->manip) return;
    c->since = c->total = step;
    say_manip(c, 0, 0, 0, 0, 0);
    if (!c->manip) return;
    c->manip = FALSE;
    say_manip(c, INTERACTION_FLAG_END, 0, 0, 0, 0);
    c->total = none;
}

static BOOL counts(const context *c, UINT32 id)
{
    UINT32 i;
    if (!c->filter) return TRUE;
    for (i = 0; i < c->nids; i++) if (c->ids[i] == id) return TRUE;
    return FALSE;
}
#define ADJUST(p, x, y) double x = c->units ? (p)->ptPixelLocation.x : (p)->ptHimetricLocation.x, y = c->units ? (p)->ptPixelLocation.y : (p)->ptHimetricLocation.y

static BOOL touching(const POINTER_INFO *p) { return (p->pointerFlags & POINTER_FLAG_INCONTACT) && !(p->pointerFlags & (POINTER_FLAG_UP | POINTER_FLAG_CANCELED | POINTER_FLAG_CAPTURECHANGED)); }

/* what the pointers did at one moment */
static void frame(context *c, const POINTER_INFO *p, UINT32 n)
{
    UINT32 i;
    BOOL any = FALSE, lost = FALSE;
    double t = 0;
    for (i = 0; i < n; i++) {
        contact *k;
        if (!counts(c, p[i].pointerId)) continue;
        t = time_of(&p[i]);
        if (!(k = of(c, p[i].pointerId))) continue;
        if (p[i].pointerFlags & (POINTER_FLAG_CANCELED | POINTER_FLAG_CAPTURECHANGED)) lost = TRUE;
        else if (p[i].pointerFlags & (POINTER_FLAG_INCONTACT | POINTER_FLAG_UP)) { ADJUST(&p[i], x, y); k->x = x; k->y = y; any = TRUE; }
    }
    if (lost) { cancel(c); return; }
    if (any) move(c, t);
    for (i = 0; i < n; i++) {
        contact *k;
        if (!counts(c, p[i].pointerId)) continue;
        t = time_of(&p[i]);
        k = of(c, p[i].pointerId);
        if (k && !touching(&p[i])) up(c, k, t);
        else if (!k && touching(&p[i])) { ADJUST(&p[i], x, y); down(c, &p[i], x, y, t); }
        if (p[i].pointerFlags & (POINTER_FLAG_WHEEL | POINTER_FLAG_HWHEEL)) { ADJUST(&p[i], x, y); wheel(c, &p[i], x, y); }
    }
}

/* ---- the functions ---------------------------------------------------------------------------- */
#define CTX(h) context *c = (context *)(h); if (!c) return E_HANDLE

static void defaults(context *c)
{
    int i;
    c->units = c->feedback = c->filter = 1;
    vx_memset(c->set, 0, sizeof(c->set));
    for (i = 0; i < 7; i++) c->inertia[i] = UNSET;
    /* all ours */
    c->wheel[MOUSE_WHEEL_PARAMETER_CHAR_TRANSLATION_X] = c->wheel[MOUSE_WHEEL_PARAMETER_CHAR_TRANSLATION_Y] = 16;
    c->wheel[MOUSE_WHEEL_PARAMETER_DELTA_SCALE] = 1.2f;
    c->wheel[MOUSE_WHEEL_PARAMETER_DELTA_ROTATION] = (float)(PI / 12);
    c->wheel[MOUSE_WHEEL_PARAMETER_PAGE_TRANSLATION_X] = c->wheel[MOUSE_WHEEL_PARAMETER_PAGE_TRANSLATION_Y] = 400;
    c->cross[0] = 20; c->cross[1] = 50; c->cross[2] = 70; c->cross[3] = 80;
    c->pivot_x = c->pivot_y = c->pivot_radius = 0;
}

VX_EXPORT HRESULT WINAPI vx_CreateInteractionContext(HINTERACTIONCONTEXT *out)
{
    context *c;
    VX_TRACE("CreateInteractionContext");
    if (!out) return E_POINTER;
    if (!(c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*c)))) return E_OUTOFMEMORY;
    defaults(c);
    forget(c);
    AcquireSRWLockExclusive(&g_lock);
    c->next = g_all;
    g_all = c;
    ReleaseSRWLockExclusive(&g_lock);
    *out = (HINTERACTIONCONTEXT)c;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_DestroyInteractionContext(HINTERACTIONCONTEXT h)
{
    context **p;
    CTX(h);
    VX_TRACE("DestroyInteractionContext");
    if (c->calling) return HRESULT_FROM_WIN32(ERROR_BUSY);          /* from its own callback */
    AcquireSRWLockExclusive(&g_lock);
    for (p = &g_all; *p && *p != c; p = &(*p)->next) ;
    if (*p) *p = c->next;
    ReleaseSRWLockExclusive(&g_lock);
    timer_off(c);
    if (c->ids) HeapFree(GetProcessHeap(), 0, c->ids);
    if (c->buf) HeapFree(GetProcessHeap(), 0, c->buf);
    HeapFree(GetProcessHeap(), 0, c);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_RegisterOutputCallbackInteractionContext(HINTERACTIONCONTEXT h, INTERACTION_CONTEXT_OUTPUT_CALLBACK tell, void *data)
{
    CTX(h);
    VX_TRACE("RegisterOutputCallbackInteractionContext");
    c->tell = tell;
    c->data = data;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetPropertyInteractionContext(HINTERACTIONCONTEXT h, INTERACTION_CONTEXT_PROPERTY which, UINT32 *value)
{
    CTX(h);
    VX_TRACE("GetPropertyInteractionContext");
    if (!value) return E_POINTER;
    if (which < 1 || which > 3) return E_INVALIDARG;
    *value = (&c->units)[which - 1];
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_SetPropertyInteractionContext(HINTERACTIONCONTEXT h, INTERACTION_CONTEXT_PROPERTY which, UINT32 value)
{
    CTX(h);
    VX_TRACE("SetPropertyInteractionContext");
    if (which < 1 || which > 3 || value > 1) return E_INVALIDARG;
    (&c->units)[which - 1] = value;                 /* (feedback: Windows draws none before Windows 8) */
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetInteractionConfigurationInteractionContext(HINTERACTIONCONTEXT h, UINT32 n, INTERACTION_CONTEXT_CONFIGURATION *conf)
{
    UINT32 i;
    CTX(h);
    VX_TRACE("GetInteractionConfigurationInteractionContext");
    if (!n) return S_OK;
    if (!conf) return E_POINTER;
    for (i = 0; i < n; i++) {
        if (conf[i].interactionId < 1 || conf[i].interactionId > 6) return E_INVALIDARG;
        conf[i].enable = c->set[conf[i].interactionId];
    }
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_SetInteractionConfigurationInteractionContext(HINTERACTIONCONTEXT h, UINT32 n, const INTERACTION_CONTEXT_CONFIGURATION *conf)
{
    UINT32 i;
    CTX(h);
    VX_TRACE("SetInteractionConfigurationInteractionContext");
    if (!n) return E_INVALIDARG;
    if (!conf) return E_POINTER;
    for (i = 0; i < n; i++) if (conf[i].interactionId < 1 || conf[i].interactionId > 6) return E_INVALIDARG;
    for (i = 0; i < n; i++) c->set[conf[i].interactionId] = conf[i].enable;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetInertiaParameterInteractionContext(HINTERACTIONCONTEXT h, UINT32 which, float *value)
{
    CTX(h);
    VX_TRACE("GetInertiaParameterInteractionContext");
    if (!value) return E_POINTER;
    if (which < 1 || which > 6) return E_INVALIDARG;
    *value = c->inertia[which];
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_SetInertiaParameterInteractionContext(HINTERACTIONCONTEXT h, UINT32 which, float value)
{
    CTX(h);
    VX_TRACE("SetInertiaParameterInteractionContext");
    if (which < 1 || which > 6 || !(value >= 0)) return E_INVALIDARG;
    c->inertia[which] = value;
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_GetMouseWheelParameterInteractionContext(HINTERACTIONCONTEXT h, UINT32 which, float *value)
{
    CTX(h);
    VX_TRACE("GetMouseWheelParameterInteractionContext");
    if (!value) return E_POINTER;
    if (which < 1 || which > 6) return E_INVALIDARG;
    *value = c->wheel[which];
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_SetMouseWheelParameterInteractionContext(HINTERACTIONCONTEXT h, UINT32 which, float value)
{
    CTX(h);
    VX_TRACE("SetMouseWheelParameterInteractionContext");
    if (which < 1 || which > 6 || value != value) return E_INVALIDARG;
    c->wheel[which] = value;
    return S_OK;
}

typedef struct { UINT32 threshold; float distance; } cross_parameter;
VX_EXPORT HRESULT WINAPI vx_GetCrossSlideParameterInteractionContext(HINTERACTIONCONTEXT h, UINT32 which, float *distance)
{
    CTX(h);
    VX_TRACE("GetCrossSlideParameterInteractionContext");
    if (!distance) return E_POINTER;
    if (which > 3) return E_INVALIDARG;
    *distance = c->cross[which];
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_SetCrossSlideParametersInteractionContext(HINTERACTIONCONTEXT h, UINT32 n, const cross_parameter *p)
{
    UINT32 i, given = 0, f;
    CTX(h);
    VX_TRACE("SetCrossSlideParametersInteractionContext");
    if (!n) return E_INVALIDARG;
    if (!p) return E_POINTER;
    for (i = 0; i < n; i++) {
        if (p[i].threshold > 3 || !(p[i].distance >= 0)) return E_INVALIDARG;
        given |= 1u << p[i].threshold;
    }
    /* "fails if [one] is enabled, but not specified" */
    f = c->set[INTERACTION_ID_CROSS_SLIDE];
    if (((f & F(CROSS_SLIDE_SELECT)) && !(given & 1)) || ((f & F(CROSS_SLIDE_SPEED_BUMP)) && (given & 6) != 6) || ((f & F(CROSS_SLIDE_REARRANGE)) && !(given & 8))) return E_INVALIDARG;
    for (i = 0; i < n; i++) c->cross[p[i].threshold] = p[i].distance;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_SetPivotInteractionContext(HINTERACTIONCONTEXT h, float x, float y, float radius)
{
    CTX(h);
    VX_TRACE("SetPivotInteractionContext");
    if (!(radius >= 0)) return E_INVALIDARG;
    c->pivot_x = x; c->pivot_y = y; c->pivot_radius = radius;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_AddPointerInteractionContext(HINTERACTIONCONTEXT h, UINT32 id)
{
    UINT32 i, *more;
    CTX(h);
    VX_TRACE("AddPointerInteractionContext");
    for (i = 0; i < c->nids; i++) if (c->ids[i] == id) return S_OK;
    more = c->ids ? HeapReAlloc(GetProcessHeap(), 0, c->ids, (c->nids + 1) * sizeof(UINT32)) : HeapAlloc(GetProcessHeap(), 0, sizeof(UINT32));
    if (!more) return E_OUTOFMEMORY;
    c->ids = more;
    c->ids[c->nids++] = id;
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_RemovePointerInteractionContext(HINTERACTIONCONTEXT h, UINT32 id)
{
    UINT32 i;
    CTX(h);
    VX_TRACE("RemovePointerInteractionContext");
    for (i = 0; i < c->nids; i++) if (c->ids[i] == id) { c->ids[i] = c->ids[--c->nids]; return S_OK; }
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetStateInteractionContext(HINTERACTIONCONTEXT h, const POINTER_INFO *p, INTERACTION_STATE *state)
{
    CTX(h);
    VX_TRACE("GetStateInteractionContext");
    if (!state) return E_POINTER;
    if (c->tapped && GetTickCount() - c->tap_tick > GetDoubleClickTime()) c->tapped = FALSE;
    *state = c->n || c->coasting ? INTERACTION_STATE_IN_INTERACTION : c->tapped ? INTERACTION_STATE_POSSIBLE_DOUBLE_TAP : INTERACTION_STATE_IDLE;
    return S_OK;
}

/* newest first, as GetPointerFrameInfoHistory gives them */
VX_EXPORT HRESULT WINAPI vx_ProcessPointerFramesInteractionContext(HINTERACTIONCONTEXT h, UINT32 frames, UINT32 pointers, const POINTER_INFO *p)
{
    CTX(h);
    VX_TRACE("ProcessPointerFramesInteractionContext");
    if (!frames || !pointers) return E_INVALIDARG;
    if (!p) return E_POINTER;
    while (frames--) frame(c, p + (SIZE_T)frames * pointers, pointers);
    return S_OK;
}

/* one pointer's history, newest first (GetPointerInfoHistory); kept oldest first */
VX_EXPORT HRESULT WINAPI vx_BufferPointerPacketsInteractionContext(HINTERACTIONCONTEXT h, UINT32 n, const POINTER_INFO *p)
{
    CTX(h);
    VX_TRACE("BufferPointerPacketsInteractionContext");
    if (!n) return E_INVALIDARG;
    if (!p) return E_POINTER;
    if (n > 0x10000 || c->nbuf > 0x10000) return E_OUTOFMEMORY;     /* nobody ever processes them */
    if (c->nbuf + n > c->room) {
        UINT32 room = (c->nbuf + n) * 2;
        POINTER_INFO *more = c->buf ? HeapReAlloc(GetProcessHeap(), 0, c->buf, room * sizeof(*p)) : HeapAlloc(GetProcessHeap(), 0, room * sizeof(*p));
        if (!more) return E_OUTOFMEMORY;
        c->buf = more;
        c->room = room;
    }
    while (n--) c->buf[c->nbuf++] = p[n];
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_ProcessBufferedPacketsInteractionContext(HINTERACTIONCONTEXT h)
{
    POINTER_INFO *b, one;
    UINT32 n, i, j;
    CTX(h);
    VX_TRACE("ProcessBufferedPacketsInteractionContext");
    b = c->buf; n = c->nbuf;
    c->buf = NULL; c->nbuf = c->room = 0;           /* (the callback may buffer more) */
    /* by time; those of one frame stay together */
    for (i = 1; i < n; i++) {
        double t = time_of(&b[i]);
        if (time_of(&b[i - 1]) <= t) continue;
        one = b[i];
        for (j = i; j && time_of(&b[j - 1]) > t; j--) b[j] = b[j - 1];
        b[j] = one;
    }
    for (i = 0; i < n; i = j) {
        for (j = i + 1; j < n && b[j].frameId == b[i].frameId && time_of(&b[j]) == time_of(&b[i]); j++) {
            UINT32 k;
            for (k = i; k < j && b[k].pointerId != b[j].pointerId; k++) ;
            if (k < j) break;                       /* the same pointer again: the next moment */
        }
        frame(c, b + i, j - i);
    }
    if (b) HeapFree(GetProcessHeap(), 0, b);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_ProcessInertiaInteractionContext(HINTERACTIONCONTEXT h)
{
    CTX(h);
    VX_TRACE("ProcessInertiaInteractionContext");
    if (c->coasting) coast_on(c);                   /* "has no effect outside inertia" */
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_StopInteractionContext(HINTERACTIONCONTEXT h)
{
    CTX(h);
    VX_TRACE("StopInteractionContext");
    cancel(c);
    c->tapped = FALSE;
    c->nbuf = 0;
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_ResetInteractionContext(HINTERACTIONCONTEXT h)
{
    CTX(h);
    VX_TRACE("ResetInteractionContext");
    forget(c);
    c->tapped = FALSE;
    c->nbuf = c->nids = 0;
    defaults(c);
    return S_OK;
}
