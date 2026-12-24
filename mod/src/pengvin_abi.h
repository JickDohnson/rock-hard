// The part of PengVIn's native mod ABI 1.6 this mod uses, so building it needs no PengVIn checkout.
// Written from crates/pengvin-mod/include/pengvin_mod.h at PengVIn 0.3.1 (2aba0df, GPL-3.0-or-later).
// Tables this mod leaves alone are only room. The assertions hold every used field in its place.
#pragma once
#include <cstddef>
#include <cstdint>

struct Utf8 { const uint8_t* data; size_t len; };
struct Pad { uint32_t buttons; float left_trigger, right_trigger, left_x, left_y, right_x, right_y; };
struct KeyChord { uint8_t vk, modifiers; };
struct PadChord { uint32_t buttons; };
struct ActionDesc {
    uint32_t size; Utf8 id, label, description; KeyChord default_key; bool consume; PadChord default_pad;
    void (*callback)(uintptr_t user, uint32_t id); uintptr_t user;
};
struct TextureLayer { uint32_t size, width, height, box_count; const uint8_t* rgba; size_t rgba_len; const uint32_t (*boxes)[4]; };
struct ScreenWatcher {                               // hears of pictures of one size that GTA draws
    uint32_t size, width, height, read_x, read_y, read_width, read_height, read_every_ms;
    void (*on_read)(uintptr_t user, uint64_t screen, const uint8_t* rgba, size_t len);
};
struct ScreenPaint {                                 // no pixels: stop painting on that screen
    uint32_t size, x, y, width, height, stride; uint64_t screen; const uint8_t* pixels;
    uint32_t flags, when_needed, when_count; const void* when;      // points of GTA's own picture, and the colours for it to show
};
struct ScreenPoint { uint32_t x, y; uint8_t colour[3], tolerance; };
struct ProgramRun { uint32_t size, argc; const char* const* argv; int32_t input; uint32_t extra, flags; };
struct ProgramStarted { uint32_t size, pid; int32_t output, errors, extra[8]; };
struct NativeWatch {                                 // hears each call the game's scripts make of a native
    uint32_t size; uint64_t hash;
    bool (*before)(uintptr_t user, uint64_t hash, const uint64_t* args, uint32_t n, uint64_t* results);
    void (*after)(uintptr_t user, uint64_t hash, const uint64_t* args, uint32_t n, const uint64_t* results);
    uintptr_t user;
};
struct PointerView { uint32_t size, flags; float x, y, picture[4]; };   // the pointer, and GTA's picture, as fractions of the window
constexpr uint32_t PROGRAM_NETWORK = 1, EVENT_EXCLUDE_SELF = 2, WINDOW_FOCUSED = 1;

struct Host {
    uint32_t abi_version, size;
    uintptr_t title_base; uint32_t title_image_size, title_timestamp;
    Utf8 mod_id, data_dir;
    uintptr_t ctx;
    void (*log)(uintptr_t ctx, uint8_t level, Utf8 text);
    void (*toast)(uintptr_t ctx, Utf8 text, uint32_t ms);
    struct { uintptr_t ctx; uint32_t (*register_action)(uintptr_t, const ActionDesc*); } actions;
    struct {
        uintptr_t ctx;
        uint32_t (*register_bool)(uintptr_t, Utf8 key, Utf8 label, Utf8 about, bool value, void (*)(uintptr_t, uint32_t, bool), uintptr_t);
        uint32_t (*register_int)(uintptr_t, Utf8 key, Utf8 label, Utf8 about, int64_t value, int64_t min, int64_t max, int64_t step,
                                 void (*)(uintptr_t, uint32_t, int64_t), uintptr_t);
        void* register_float;
        uint32_t (*register_choice)(uintptr_t, Utf8 key, Utf8 label, Utf8 about, const Utf8* options, size_t n, uint32_t value, void (*)(uintptr_t, uint32_t, uint32_t), uintptr_t);
        void* register_button;
        bool (*get_bool)(uintptr_t, uint32_t);
        bool (*set_bool)(uintptr_t, uint32_t, bool);
        int64_t (*get_int)(uintptr_t, uint32_t);
        bool (*set_int)(uintptr_t, uint32_t, int64_t);
        void* get_set_float[2];
        uint32_t (*get_choice)(uintptr_t, uint32_t);
        bool (*set_choice)(uintptr_t, uint32_t, uint32_t);
    } config;
    struct {
        void* resolve_and_exists[2];
        bool (*invoke)(uint64_t hash, const uint64_t* args, size_t n, uint64_t* results, size_t room);
        void* script_thread[2];
    } natives;
    struct {
        bool (*read)(uintptr_t at, uint8_t* to, size_t n);   // false, never a fault. Also reads what the kernel's copy refuses
        void* write_to_tid[6];
    } memory;
    uint8_t patches_to_hooks[368 - 304];
    struct {
        uintptr_t ctx;
        void* focus_to_pointer_pos[6];
        void (*set_cursor_visible)(uintptr_t, bool);     // also makes the mouse count while PengVIn's keyboard and mouse are off
        void* window_focused;
    } input;
    uint8_t audio[616 - 440];
    struct {
        uintptr_t ctx;
        uint64_t (*subscribe)(uintptr_t, Utf8 name, void (*)(uintptr_t user, Utf8 name, Utf8 payload), uintptr_t user);
        bool (*unsubscribe)(uintptr_t, uint64_t);
        bool (*emit)(uintptr_t, Utf8 name, Utf8 payload, uint32_t flags);
    } events;
    uint8_t world[56];
    Utf8 mod_dir;
    struct {
        uintptr_t ctx;
        bool (*is_down)(uintptr_t, uint32_t);
        bool (*get_binding)(uintptr_t, uint32_t id, KeyChord*, PadChord*);
        void* format_binding;
    } actions_ext;
    uint8_t memory_ext[808 - 752];
    struct {                                         // reads back the frame GTA shows, or a part of it
        uintptr_t ctx;
        void* overlay_and_notify[2];
        bool (*last_extent)(uintptr_t, uint32_t* w, uint32_t* h);
        void (*request)(uintptr_t, uint32_t seq, bool has_rect, const uint32_t (*rect)[4]);
        bool (*has_ready)(uintptr_t);
        bool (*take)(uintptr_t, void (*)(uintptr_t user, uint32_t seq, uint32_t w, uint32_t h, bool has_rect, const uint32_t (*rect)[4], const uint8_t* rgba, size_t len), uintptr_t user);
        void* textures[9];
    } frames;
    uint8_t fibers_and_draw2d[1048 - 936];
    struct {
        uintptr_t ctx;
        void* block_key;
        bool (*inject_key)(uintptr_t, uint8_t vk, bool down);     // as if the player pressed it. Mods don't hear it
        void* text_to_pad_keys[4];
    } input_ext;
    uint8_t natives_ext[1136 - 1104];
    struct {
        uintptr_t ctx;
        bool (*set)(uintptr_t, const TextureLayer*);
        bool (*clear)(uintptr_t, uint32_t w, uint32_t h);
        uint64_t (*laid)(uintptr_t, uint32_t w, uint32_t h);
    } texture_layers;
    struct {
        uintptr_t ctx;
        uint64_t (*watch)(uintptr_t, const ScreenWatcher*, uintptr_t user);
        bool (*unwatch)(uintptr_t, uint64_t);
        bool (*paint)(uintptr_t, uint64_t, const ScreenPaint*);
    } screens;
    struct { uintptr_t ctx; int32_t (*run)(uintptr_t, const ProgramRun*, ProgramStarted*); } programs;
    uint8_t command_to_code[1392 - 1216];
    struct {
        uintptr_t ctx;
        void* buttons_and_extras[2];
        bool (*pointer_view)(uintptr_t, PointerView*);
        void* rumble;
    } input_more;
    uint8_t pause_menu[1456 - 1432];
    struct {
        uintptr_t ctx;
        uint64_t (*watch)(uintptr_t, const NativeWatch*);
        void* unwatch;
    } native_watch;
    struct {
        uintptr_t ctx;
        size_t (*key_text)(uintptr_t, uint8_t vk, uint8_t modifiers, uint8_t* out, size_t cap);
        void* scan_code;
        uint32_t (*window_state)(uintptr_t);          // WINDOW_FOCUSED and more
    } keyboard;
    uint8_t net_to_http[1624 - 1512];
};
struct Callbacks {
    uint32_t size; uintptr_t user;
    void (*tick)(uintptr_t, uint32_t frame, double dt, bool player_ready);
    void* overlay;
    bool (*on_key)(uintptr_t, uint8_t vk, bool down, uint16_t repeats, uint8_t modifiers);
    bool (*on_mouse)(uintptr_t, uint8_t buttons, int32_t dx, int32_t dy, int32_t wheel);
    uint32_t (*on_gamepad)(uintptr_t, uint32_t slot, bool connected, Pad*);
    void (*shutdown)(uintptr_t);
};
#define AT(field, at) static_assert(offsetof(Host, field) == at)
AT(data_dir, 40); AT(log, 64); AT(actions, 80); AT(config, 96); AT(events, 616); AT(mod_dir, 704); AT(actions_ext, 720);
AT(natives, 208); AT(memory, 248); AT(native_watch, 1456); AT(input, 368); AT(input_more, 1392); AT(frames, 808); AT(input_ext, 1048); AT(texture_layers, 1136); AT(screens, 1168); AT(programs, 1200); AT(keyboard, 1480);
#undef AT
static_assert(sizeof(Host) == 1624 && sizeof(Callbacks) == 64 && sizeof(ActionDesc) == 80 && sizeof(Pad) == 28);
static_assert(sizeof(ScreenWatcher) == 40 && sizeof(ScreenPaint) == 64 && sizeof(TextureLayer) == 40 && sizeof(ProgramRun) == 32 && sizeof(ProgramStarted) == 48);

// VISE's GameUI table (core/include/vise/game_ui.hpp, MIT), as far as phone_overlay_set. It adds the
// tile on the phone's home screen. Every call is for the script thread. PandaMart uses the same calls.
struct GameUi {
    uint32_t size, version, available, reserved;
    void* ctx;
    void* status_to_page[15];
    int32_t (*app_add)(void*, const char* name, const char* label, uint64_t icon, uint32_t* id);
    int32_t (*app_remove)(void*, uint32_t id);
    void* reminder_to_texture[22];
    int32_t (*is_open)(void*, int32_t* open);
    void* rect_to_contact[5];
    int32_t (*app_poll)(void*, uint32_t id, uint32_t* opened);
    void* mission_to_messages[25];
    int32_t (*picture_rgba)(void*, const char* name, uint32_t w, uint32_t h, const uint8_t* rgba, size_t len, uint64_t* key);
    void* grid_to_state[5];
    int32_t (*overlay_set)(void*, uint32_t token, int32_t active, const char* label);
};
static_assert(offsetof(GameUi, app_add) == 144 && offsetof(GameUi, is_open) == 336 && offsetof(GameUi, app_poll) == 384);
static_assert(offsetof(GameUi, picture_rgba) == 592 && offsetof(GameUi, overlay_set) == 640);
