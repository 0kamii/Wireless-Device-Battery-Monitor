#pragma once
// A window with the redesigned look: its own title bar, painted controls with keyboard focus
// and names for screen readers, and the moving pixel scenes. The dialogs, the dashboard and the history are made of it.
#include <windows.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "krispy_ui.h"
#include "pixel_gear.h"

namespace kwin {

enum class Look { Plain, Primary, Danger };
enum class Role { Button, Check, Radio, Tab, Row, Combo, Text };

// The style new windows open in; the app sets it when it starts and when the user changes it.
void SetStyle(int style);
int CurrentStyle();

struct Access;

class Window {
public:
    HWND wnd = nullptr;

    virtual ~Window();
    // `w` x `h`: all of it, in design px, without the banner. `app`: with a taskbar button, minimise and maximise, and a frame to drag.
    bool Open(HWND owner, const std::wstring& title, float w, float h, bool app = false);
    // Shows it and waits until it is closed; returns the result given to Close (0: closed another way).
    int Modal();
    void Close(int result = 0);
    void Repaint();
    void Resize(float w, float h);
    void Restyle();  // after SetStyle
    void Title(const std::wstring& s) { title = s; SetWindowTextW(wnd, s.c_str()); Repaint(); }
    void MinSize(float w, float h) { minW_ = w, minH_ = h; }  // an `app` window can be made larger, and this small
#ifdef KRISPY_SHOTS
    void Shot(const wchar_t* path);
#endif

protected:
    static constexpr float kBar = 44;  // the title bar
    // Set before Open. `cls`: its window class instead of the common one. `fixed`: an `app` window that keeps its size.
    // `bare`: the title bar shows no icon or title, and Paint calls Tools() itself, on top of what it draws there.
    const wchar_t* cls = nullptr;
    bool fixed = false, bare = false;
    float bar = kBar;
    float W = 0, H = 0, k = 1;
    float y0 = kBar;                   // where the content starts: below the title bar (and the banner)
    int style = 0;
    bool dark = true;
    int hover = 0, pressed = 0, focus = 0;
    float mx = -1, my = -1;            // the mouse, design px
    std::wstring title;
    const kui::Tok& t() const { return kui::Tokens(style, dark); }
    bool pixel() const { return style != kui::kClassic; }

    virtual void Paint(kui::Canvas& c) = 0;
    virtual void Click(int) {}
    virtual bool Key(WPARAM) { return false; }     // before Tab, Enter and Esc get their usual meaning
    virtual void Wheel(float) {}                   // design px
    virtual void Moved() {}                        // the mouse moved (mx, my)
    virtual void Edited(int) {}                    // an edit box's text changed
    virtual void Tick() {}                         // from Every()
    virtual void Closed() {}
    virtual int Default() { return 0; }            // the button Enter presses
    virtual void Focused(int) {}                   // the keyboard moved to this control
    // Before the window's own handling; true: handled, with `result`.
    virtual bool Message(UINT, WPARAM, LPARAM, LRESULT& result) { return result = 0, false; }

    // Call these from Paint. Ids are positive; the same id may not be used twice.
    void Hot(int id, float x, float y, float w, float h, const std::wstring& name, Role role = Role::Button, bool enabled = true, bool on = false);
    // From here on controls can only be clicked between these heights (a scrolled part); 0, 0: everywhere. They all keep
    // the keyboard: Place tells where one was painted, so Focused can scroll to it.
    void Within(float top, float bottom) { from_ = top, to_ = bottom; }
    bool Place(int id, float& y, float& h) const;
    // A button; `w` 0: as wide as its label asks. Returns its width.
    float Button(kui::Canvas& c, int id, float x, float y, const std::wstring& label, Look look = Look::Plain, bool enabled = true, float w = 0, float h = 36);
    float ButtonWidth(const kui::Canvas& c, const std::wstring& label) const { return c.Width(label, 13, pixel() ? 800 : 700) + 32; }
    // A tab or a period: filled when chosen. Returns its width.
    float Tab(kui::Canvas& c, int id, float x, float y, const std::wstring& label, bool on);
    // A row of buttons from the right: the last one ends at `right`.
    struct Item { int id; std::wstring label; Look look = Look::Plain; bool enabled = true; };
    void Foot(kui::Canvas& c, float right, float y, const std::vector<Item>& items);
    void Field(kui::Canvas& c, float x, float y, float w, float h, bool bad = false, bool focused = false);
    void Drop(kui::Canvas& c, int id, float x, float y, float w, const std::wstring& value, const std::wstring& name, bool enabled = true, float h = 36);
    void Check(kui::Canvas& c, float x, float y, bool on);
    float Keycap(kui::Canvas& c, const std::wstring& keys, float x, float y, float h);
    void Chip(kui::Canvas& c, const char* icon, float x, float y, kui::Col ink, kui::Col back);  // 48 (Pixel: 56) square
    void FocusRing(kui::Canvas& c, int id, float x, float y, float w, float h, float r);
    // A moving scene; `key` tells the scenes of one window apart. `over` draws what lies on it.
    // `show`: only this much of its top is seen (0: all).
    void Scene(kui::Canvas& c, int key, float x, float y, float scale, const gear::Cfg& cfg, std::function<void(kui::Canvas&)> over = nullptr, float show = 0);
    void Tools(kui::Canvas& c);  // minimise, maximise and close
    // Redraws one part at once, without painting the rest; nothing when a full Paint is due anyway.
    void Patch(float x, float y, float w, float h, const std::function<void(kui::Canvas&)>& draw);
    bool mute = false;           // while set, Hot does nothing: what is painted cannot be used
    // The scene above the title bar (Pixel and Christmas), set before Open.
    void Banner(const gear::Cfg& cfg, float h = 72) { banner_ = cfg, bannerH_ = h; }

    // Edit boxes are Windows' own, without a frame: Field() draws it. `at`: the box; the text sits inside.
    HWND Edit(int id, const std::wstring& text, int limit, const std::wstring& cue = L"", bool number = false);
    void PlaceEdit(HWND edit, float x, float y, float w, float h);
    static std::wstring TextOf(HWND edit);
    void Every(unsigned ms);  // Tick(); 0: stop
    void Focus(int id) { focus = id; keys_ = true; Repaint(); }

private:
    friend struct Access;
    struct Target { int id; float x, y, w, h; std::wstring name; Role role; bool enabled, on; float top, tall; };
    struct Moving { gear::Cfg cfg; gear::State state; float x = 0, y = 0, scale = 1, show = 0; std::function<void(kui::Canvas&)> over; bool seen = false; unsigned long long at = 0; };
    std::vector<Target> targets_;
    std::map<int, Moving> scenes_;
    kui::Canvas* cv_ = nullptr;
    bool dirty_ = true, app_ = false, keys_ = false, over_ = false;
    int result_ = 0;
    gear::Cfg banner_;
    float bannerH_ = 0, minW_ = 0, minH_ = 0, from_ = 0, to_ = 0;
    HFONT font_ = nullptr;
    HBRUSH brush_ = nullptr;
    HWND owner_ = nullptr;
    std::vector<HWND> edits_;
    std::vector<Access*> access_;

    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT On(UINT msg, WPARAM wp, LPARAM lp);
    void Draw();
    void StepScenes();
    void SceneTimer();
    int At(float x, float y) const;
    void Move(LPARAM lp);
    void NextFocus(int dir);
    void Fonts();
    float Side(float x, float w) const;  // mirrored for right-to-left languages
};

// The small questions. `icon`: a name for krispy_ui's icons ("trash", "refresh", "warn").
// `danger`: Yes loses something, so No is the usual answer.
bool Ask(HWND owner, const std::wstring& title, const std::wstring& text, const char* icon, bool danger = true);
void Say(HWND owner, const std::wstring& title, const std::wstring& text, const char* icon = "warn");
// One line of text; `check` returns what is wrong with it, empty when it is fine.
bool Prompt(HWND owner, const std::wstring& title, const std::wstring& label, const std::wstring& value, int limit,
            const std::function<std::wstring(const std::wstring&)>& check, std::wstring& result, const char* scene = "mouse");

}  // namespace kwin
