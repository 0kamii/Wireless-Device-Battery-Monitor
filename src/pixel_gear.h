#pragma once
// The small animated scenes of the Pixel and Christmas styles: a device afloat in its battery,
// three glasses for earbuds, a pixel chart, the hub's app machines and its town. Drawn in square cells into a
// kui::Canvas. Nothing here keeps time by itself: the owner steps the state from its own timer, and stops when hidden.
#include <string>
#include <vector>

#include "krispy_ui.h"

namespace gear {

enum class Scene { Gear, Trio, Chart, Tube, Radar, Game, App, Town };
// A battery's state first, then an app's.
enum class St { Ok, Charging, Low, Full, Asleep, Steps, Unknown, Off, None, Failed, Busy, Removing, Running, Update, Idle, Done };

struct Part { const char* id; int level; bool charging; };
struct House { St st = St::None; float part = 0; };

struct Cfg {
    // Sizes are in the scene's own px; `c` px make a cell.
    float w = 160, h = 64, c = 4, r = -1;  // r: corner radius; -1: by size
    Scene scene = Scene::Gear;
    const char* id = "mouse";  // the sprite, and with it the colours
    St st = St::Ok;
    float v = 50;  // level 0..100
    int seed = 1;
    bool xmas = false, live = false, still = false;
    bool noSprite = false, noPercent = false, noSnow = false, noValue = false, noHat = false, axis = false, sweep = false, noTree = false;
    bool bigArt = false;  // the full-size sprite, also in a small scene
    int steps = 2;  // St::Steps: glasses filled, of three
    bool ownValue = false;  // `value` is shown instead of the level
    std::wstring value, tag, title, sub, note;
    float fs = 0, vx = -1, vy = -1, pad = 20, titleSize = 22, subSize = 13, noteRight = 20, tagSize = 11, edge = 0;  // edge: the outline of the value; 0: by size
    float top = 0.24f, sx = -1, cx = 0.5f, quiet = 0;
    int x0 = 0, townX = 112, treeX = 100;
    std::vector<float> hist;  // levels of the last day, evenly spaced; empty: none
    std::string fore;         // set: a dotted slope down to empty on the right
    std::vector<Part> parts;
    std::vector<House> houses;
    const char* app = "bat";  // bat, np, mix, pom, todo, wid
    float part = 0, from = 0;  // progress 0..1
    kui::Col mid = 0, deep = 0, dark = 0, foam = 0, bg = 0;  // own colours; 0: the scene's
};

struct Bit { float x, y, vx, vy, life; int i; };

struct State {
    double t = 0;
    float level = -1;
    float mx = -99, my = -99;  // the mouse, in cells
    bool hot = false;          // pointed at
    bool splash = false;
    int splashX = 0, splashY = 0;
    double splashAt = 0, jumpAt = -9;
    std::vector<Bit> bits;
    St was = St::Ok;
    bool begun = false;
};

// Forward by `dt` seconds (0: the still picture used when animations are off).
void Step(State& s, const Cfg& c, float dt);
// A click at (x, y), and the mouse at (x, y) or gone, in the scene's px.
void Splash(State& s, const Cfg& c, float x, float y);
void Point(State& s, const Cfg& c, float x, float y);
void Leave(State& s);
// How often to step it, in ms.
unsigned Interval(const State& s, const Cfg& c);

// Draws the scene with its left top at (x, y), `scale` design px to one of its px.
void Draw(kui::Canvas& to, float x, float y, float scale, const Cfg& c, State& s);

// The rows of the sprite `name`: a letter for each cell, '.' for none, '/' after a row; null when there is none.
const char* Rows(const char* name);
// One sprite of the table, centred in a square of `size` design px, in whole cells; `pal`: colours by letter, 'a' for the rest.
struct Ink { char ch; kui::Col c; };
void Sprite(kui::Canvas& to, const char* name, float x, float y, float size, const std::vector<Ink>& pal);
// The colours of the sprite `id` in its own scene (a, b, k, w, g, r, y).
std::vector<Ink> SpriteInk(const char* id, bool xmas);

}  // namespace gear
