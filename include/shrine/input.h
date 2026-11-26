#ifndef SHRINE_INPUT_H
#define SHRINE_INPUT_H

/* Draft v0: host input ABI. C99/C++ compatible, in-process only.
 * Coordinates: surface-local logical points, top-left origin, y down.
 * Text: valid UTF-8, offsets in UTF-8 bytes at scalar boundaries.
 * Times: monotonic nanoseconds, arbitrary host epoch.
 * All calls on the host UI thread; never call PLAN synchronously.
 */
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct si_host si_host;
typedef uint64_t si_surface, si_pointer, si_session, si_gesture;
typedef struct { float x, y; } si_point;
typedef struct { float x, y, w, h; } si_rect;
typedef struct { const char *ptr; size_t len; } si_text;
typedef struct { uint64_t start, end; } si_range; /* half-open */

#define SI_NO_OFFSET UINT64_MAX
static inline si_range si_no_range(void) {
    si_range r = {UINT64_MAX, UINT64_MAX}; return r;
}

enum { SI_SHIFT=1u, SI_CTRL=2u, SI_ALT=4u, SI_META=8u,
       SI_CAPS=16u, SI_NUM=32u, SI_FN=64u };
enum { SI_MOUSE=1, SI_TOUCH, SI_PEN, SI_ERASER };
enum { SI_ENTER=1, SI_LEAVE, SI_DOWN, SI_MOVE, SI_UP, SI_CANCEL };
enum { SI_PRIMARY=1u, SI_SECONDARY=2u, SI_MIDDLE=4u,
       SI_BACK=8u, SI_FORWARD=16u };
enum { SI_HAS_PRESSURE=1u, SI_HAS_TILT=2u, SI_HAS_TWIST=4u,
       SI_HAS_CONTACT=8u, SI_HOVER=16u };
typedef struct {
    si_pointer id;
    uint32_t kind, phase, buttons, changed_button, modifiers, valid;
    si_point position;
    float pressure; /* 0..1 */
    si_point tilt;  /* radians from surface normal, along x/y */
    float twist;    /* radians */
    si_point contact; /* contact ellipse width/height in points */
} si_pointer_event;

enum { SI_KEY_DOWN=1, SI_KEY_UP, SI_KEY_REPEAT };
enum { SI_KEY_CONSUMED_BY_TEXT=1u };
typedef struct {
    uint32_t physical; /* USB HID usage: page << 16 | usage */
    uint32_t logical;  /* Unicode scalar, or SI_KEY_SPECIAL_BASE + HID usage */
    uint32_t phase, modifiers, flags;
} si_key_event;
#define SI_KEY_SPECIAL_BASE 0x110000u

enum { SI_BEGIN=1, SI_UPDATE, SI_END, SI_ABORT, SI_DISCRETE };
enum { SI_POINTS=1, SI_LINES, SI_PAGES };
typedef struct {
    si_point position, delta; /* content displacement, not wheel rotation */
    uint32_t unit, phase, momentum, modifiers;
} si_scroll_event;
enum { SI_TRANSFORM=1, SI_SWIPE };
typedef struct {
    si_gesture id;
    uint32_t kind, phase, modifiers;
    si_point center, translate; /* incremental translation */
    float scale, rotation; /* incremental factor and radians; neutral 1,0 */
} si_gesture_event;

/* Native text services edit a local optimistic mirror. Each mutation
 * advances its revision by one. Ranges use the pre-edit mirror unless
 * explicitly described otherwise. Composition is transient UI state.
 */
enum { SI_TEXT_REPLACE=1, SI_TEXT_SELECT, SI_TEXT_MARK,
       SI_TEXT_UNMARK, SI_TEXT_CANCEL, SI_TEXT_ACTION };
enum { SI_ACT_SUBMIT=1, SI_ACT_BACKSPACE, SI_ACT_DELETE,
       SI_ACT_LEFT, SI_ACT_RIGHT, SI_ACT_UP, SI_ACT_DOWN,
       SI_ACT_HOME, SI_ACT_END, SI_ACT_TAB, SI_ACT_ESCAPE,
       SI_ACT_UNDO, SI_ACT_REDO, SI_ACT_CUT, SI_ACT_COPY, SI_ACT_PASTE,
       SI_ACT_SELECT_ALL };
typedef struct {
    si_session session;
    uint64_t epoch, before, after;
    uint32_t kind, action, modifiers;
    si_range range; /* replacement or new selection */
    si_text text;   /* replacement/marked text */
    si_range selection; /* absolute post-edit selection for REPLACE/MARK */
} si_text_event;

enum { SI_SURFACE_RESIZE=1, SI_SURFACE_FOCUS, SI_SURFACE_CLOSE,
       SI_SURFACE_OCCLUSION, SI_SURFACE_INSETS, SI_SURFACE_SUSPEND,
       SI_SURFACE_RESUME };
typedef struct {
    uint32_t kind, value; /* bool for focus/occlusion */
    float width, height, scale;
    float inset_top, inset_right, inset_bottom, inset_left;
} si_surface_event;

enum { SI_EV_POINTER=1, SI_EV_KEY, SI_EV_SCROLL, SI_EV_GESTURE,
       SI_EV_TEXT, SI_EV_SURFACE, SI_EV_CLIPBOARD };
typedef struct {
    uint64_t request;
    int32_t status;
    si_text mime, bytes; /* bytes may be arbitrary binary */
} si_clipboard_event;
typedef struct {
    si_surface surface;
    uint64_t time_ns, seq; /* seq strictly increasing per host */
    uint32_t kind;
    union {
        si_pointer_event pointer;
        si_key_event key;
        si_scroll_event scroll;
        si_gesture_event gesture;
        si_text_event text;
        si_surface_event surface;
        si_clipboard_event clipboard;
    } as;
} si_event;

/* Queue: borrowed batch and nested payloads valid until consume.
 * Only one batch outstanding. Host may coalesce adjacent motion/scroll
 * updates, never across intervening discrete events or gesture phases.
 * Raw pointer mode preserves samples (including historical pen samples).
 * No silent loss of discrete events; backend must surface resource failure.
 */
typedef struct { const si_event *events; size_t count; } si_batch;
si_batch si_poll(si_host *h);
void si_consume(si_host *h, size_t count);
void si_capture(si_host *h, si_surface s, si_pointer p, int enabled);
void si_raw_pointer(si_host *h, si_surface s, int enabled);

enum { SI_CURSOR_DEFAULT=1, SI_CURSOR_TEXT, SI_CURSOR_HAND,
       SI_CURSOR_CROSSHAIR, SI_CURSOR_MOVE, SI_CURSOR_HIDDEN,
       SI_CURSOR_RESIZE_X, SI_CURSOR_RESIZE_Y,
       SI_CURSOR_RESIZE_NW_SE, SI_CURSOR_RESIZE_NE_SW };
void si_cursor(si_host *h, si_surface s, uint32_t cursor);

/* Text mirror. v0 deliberately supplies the entire active editable buffer.
 * Secure fields must opt out of prediction/learning where supported.
 * Session ID never reused; epoch changes on authoritative reset.
 */
enum { SI_TEXT_MULTILINE=1u, SI_TEXT_SECURE=2u, SI_TEXT_NO_PREDICT=4u,
       SI_TEXT_NO_SPELL=8u, SI_TEXT_NO_AUTOCAP=16u };
enum { SI_KEYBOARD_DEFAULT=1, SI_KEYBOARD_EMAIL, SI_KEYBOARD_URL,
       SI_KEYBOARD_NUMBER, SI_KEYBOARD_DECIMAL, SI_KEYBOARD_PHONE };
typedef struct {
    si_session id;
    uint64_t epoch, revision;
    si_text text;
    si_range selection, marked; /* absent marked: both UINT64_MAX */
    uint32_t flags, keyboard;
} si_text_state;

typedef struct {
    si_range range;
    si_rect rect;
    uint32_t rtl; /* visual run direction */
} si_text_box;
typedef struct {
    si_session id;
    uint64_t epoch, revision;
    si_rect caret, viewport;
    const si_text_box *boxes; /* visible glyph-cluster/caret geometry */
    size_t count;
} si_text_geometry;

enum { SI_OK=0, SI_STALE=1, SI_INVALID=2, SI_UNSUPPORTED=3, SI_FAILED=4 };
/* Open/reset copies state, cancels previous composition on reset.
 * Updates to an existing session require a strictly newer epoch.
 * Native edits must not be echoed as resets; acknowledge them instead.
 */
int si_text_open(si_host *h, si_surface s, const si_text_state *state);
void si_text_close(si_host *h, si_surface s, si_session id);
int si_text_ack(si_host *h, si_surface s, si_session id,
                uint64_t epoch, uint64_t revision);
int si_text_layout(si_host *h, si_surface s, const si_text_geometry *geometry);
void si_text_keyboard(si_host *h, si_surface s, int visible);

/* Clipboard can require platform permission or async data transfer.
 * Exactly one completion event per accepted request; request IDs unique
 * among outstanding operations. Input payloads copied before return.
 */
int si_clipboard_read(si_host *h, si_surface s, uint64_t request, si_text mime);
int si_clipboard_write(si_host *h, si_surface s, uint64_t request,
                       si_text mime, si_text bytes);

#ifdef __cplusplus
}
#endif
#endif
