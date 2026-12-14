#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_mixer.h>
#include <SDL2/SDL_ttf.h>
#include "quickjs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef __vita__
#include <psp2/io/stat.h>
#endif

namespace {

constexpr int WIN_W = 960;
constexpr int WIN_H = 544;

// Native 1:1 400x400 logical canvas
constexpr int SCENE_LOGICAL = 400;
constexpr int SCENE_DST_W = 400;
constexpr int SCENE_DST_H = 400;
constexpr int SCENE_PLAY_X = 40;
constexpr int SCENE_CENTER_X = (WIN_W - SCENE_LOGICAL) / 2; // 280
constexpr int SCENE_DST_Y = (WIN_H - SCENE_LOGICAL) / 2;    // 72

// Right dialog & choices panel (shown only in PLAYING state)
constexpr int PANEL_X = 472;
constexpr int PANEL_Y = 36;
constexpr int PANEL_W = 456;
constexpr int PANEL_H = 472;

enum AppState {
  APP_INTRO = 0,
  APP_LOADING = 1,
  APP_PLAYING = 2,
};

std::string resolvePath(const std::string& p) {
#ifdef __vita__
  if (p.find(':') == std::string::npos) {
    return "app0:" + p;
  }
#endif
  return p;
}

std::string readFileText(const std::string& path) {
  std::ifstream ifs(resolvePath(path), std::ios::binary);
  if (!ifs) {
    std::cerr << "Failed to open file: " << path << "\n";
    return "";
  }
  std::ostringstream ss;
  ss << ifs.rdbuf();
  return ss.str();
}

SDL_Color parseCssColor(const std::string& s) {
  if (s == "black") return {0, 0, 0, 255};
  if (s == "white") return {255, 255, 255, 255};
  if (s == "orange") return {255, 165, 0, 255};
  if (s == "grey" || s == "gray") return {160, 160, 160, 255};
  if (s.size() == 7 && s[0] == '#') {
    unsigned int rgb = 0;
    if (std::sscanf(s.c_str() + 1, "%x", &rgb) == 1) {
      return {
          static_cast<Uint8>((rgb >> 16) & 0xFF),
          static_cast<Uint8>((rgb >> 8) & 0xFF),
          static_cast<Uint8>(rgb & 0xFF),
          255,
      };
    }
  }
  return {255, 255, 255, 255};
}

int parseFontSize(const std::string& font) {
  int sz = 16;
  std::sscanf(font.c_str(), "%d", &sz);
  return std::clamp(sz, 10, 48);
}

struct TimerEntry {
  int id = 0;
  JSValue fn = JS_UNDEFINED;
  Uint64 nextFireMs = 0;
  Uint64 intervalMs = 0;
  bool repeat = false;
  bool cancelled = false;
};

struct PendingImage {
  std::string path;
  JSValue cb = JS_UNDEFINED;
};

struct SoundEntry {
  Mix_Music* music = nullptr;
  double volume = 1.0;
};

struct App {
  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  SDL_Texture* sceneTarget = nullptr;
  SDL_GameController* controller = nullptr;

  std::unordered_map<int, TTF_Font*> fonts;
  std::vector<SDL_Texture*> images;
  std::unordered_map<std::string, int> imageCache;
  std::deque<PendingImage> pendingImages;
  int totalImagesQueued = 0;
  int imagesLoaded = 0;

  std::unordered_map<std::string, SoundEntry> sounds;
  std::string currentMusicId;

  JSRuntime* rt = nullptr;
  JSContext* ctx = nullptr;
  int nextTimerId = 1;
  std::vector<TimerEntry> timers;

  int appState = APP_INTRO;
  std::string dialogText;
  Uint64 dialogChangedMs = 0;
  std::vector<std::string> choices;
  int selectedChoice = 0;
  std::vector<SDL_Rect> choiceRects;
  SDL_Rect soundBtnRect = {PANEL_X + PANEL_W - 96, PANEL_Y + PANEL_H - 34, 88, 26};
  bool soundEnabled = true;
  bool running = true;

  TTF_Font* getFont(int size) {
    auto it = fonts.find(size);
    if (it != fonts.end()) return it->second;
    std::string p = resolvePath("assets/DejaVuSansMono.ttf");
    TTF_Font* f = TTF_OpenFont(p.c_str(), size);
    if (!f) {
      std::cerr << "TTF_OpenFont failed: " << TTF_GetError() << "\n";
      return nullptr;
    }
    fonts[size] = f;
    return f;
  }

  void drawTextLine(SDL_Renderer* r,
                    TTF_Font* font,
                    const std::string& text,
                    int x,
                    int y,
                    SDL_Color color,
                    bool centered = false) {
    if (!font || text.empty()) return;
    SDL_Surface* surf = TTF_RenderUTF8_Blended(font, text.c_str(), color);
    if (!surf) return;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
    if (tex) {
      SDL_SetTextureAlphaMod(tex, color.a);
      SDL_Rect dst = {centered ? (x - surf->w / 2) : x, y, surf->w, surf->h};
      SDL_RenderCopy(r, tex, nullptr, &dst);
      SDL_DestroyTexture(tex);
    }
    SDL_FreeSurface(surf);
  }

  std::vector<std::string> wrapLines(TTF_Font* font,
                                     const std::string& text,
                                     int maxW) {
    std::vector<std::string> out;
    if (!font || text.empty()) return out;
    std::istringstream iss(text);
    std::string word;
    std::string cur;
    while (iss >> word) {
      std::string test = cur.empty() ? word : (cur + " " + word);
      int w = 0, h = 0;
      TTF_SizeUTF8(font, test.c_str(), &w, &h);
      if (w > maxW && !cur.empty()) {
        out.push_back(cur);
        cur = word;
      } else {
        cur = test;
      }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
  }
};

App* gApp = nullptr;

void dumpJsException(JSContext* ctx) {
  JSValue exc = JS_GetException(ctx);
  const char* str = JS_ToCString(ctx, exc);
  std::cerr << "[JS ERROR] " << (str ? str : "(unknown)") << "\n";
  if (str) JS_FreeCString(ctx, str);
  JSValue stack = JS_GetPropertyStr(ctx, exc, "stack");
  if (!JS_IsUndefined(stack)) {
    const char* s = JS_ToCString(ctx, stack);
    if (s) {
      std::cerr << s << "\n";
      JS_FreeCString(ctx, s);
    }
  }
  JS_FreeValue(ctx, stack);
  JS_FreeValue(ctx, exc);
}

// --- Native JS bindings ---

JSValue js_nativeLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  int level = 0;
  if (argc >= 1) JS_ToInt32(ctx, &level, argv[0]);
  const char* msg = (argc >= 2) ? JS_ToCString(ctx, argv[1]) : "";
  if (level >= 2) {
    std::cerr << "[JS ERR] " << (msg ? msg : "") << "\n";
  } else if (level == 1) {
    std::cerr << "[JS WARN] " << (msg ? msg : "") << "\n";
  }
  if (msg) JS_FreeCString(ctx, msg);
  return JS_UNDEFINED;
}

JSValue js_setTimeoutCommon(JSContext* ctx, int argc, JSValueConst* argv, bool repeat) {
  if (argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_NewInt32(ctx, 0);
  double delayMs = 0;
  if (argc >= 2) JS_ToFloat64(ctx, &delayMs, argv[1]);
  if (delayMs < 0) delayMs = 0;
  TimerEntry t;
  t.id = gApp->nextTimerId++;
  t.fn = JS_DupValue(ctx, argv[0]);
  t.intervalMs = static_cast<Uint64>(delayMs);
  t.nextFireMs = SDL_GetTicks64() + t.intervalMs;
  t.repeat = repeat;
  gApp->timers.push_back(t);
  return JS_NewInt32(ctx, t.id);
}

JSValue js_setTimeout(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  return js_setTimeoutCommon(ctx, argc, argv, false);
}

JSValue js_setInterval(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  return js_setTimeoutCommon(ctx, argc, argv, true);
}

JSValue js_clearTimer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  int id = 0;
  if (argc >= 1) JS_ToInt32(ctx, &id, argv[0]);
  for (auto& t : gApp->timers) {
    if (t.id == id) t.cancelled = true;
  }
  return JS_UNDEFINED;
}

JSValue js_nativeSetAppState(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc >= 1) {
    int st = 0;
    JS_ToInt32(ctx, &st, argv[0]);
    gApp->appState = st;
  }
  return JS_UNDEFINED;
}

JSValue js_nativeQueueImage(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
  const char* url = JS_ToCString(ctx, argv[0]);
  std::string path = url ? url : "";
  if (url) JS_FreeCString(ctx, url);
  gApp->pendingImages.push_back({path, JS_DupValue(ctx, argv[1])});
  gApp->totalImagesQueued++;
  return JS_UNDEFINED;
}

void processPendingImages(App& app) {
  if (app.pendingImages.empty()) return;
  Uint64 startMs = SDL_GetTicks64();
  int loadedThisFrame = 0;
  while (!app.pendingImages.empty() && loadedThisFrame < 6 && (SDL_GetTicks64() - startMs) < 16) {
    PendingImage item = app.pendingImages.front();
    app.pendingImages.pop_front();

    int imgId = -1;
    int w = 0, h = 0;
    auto it = app.imageCache.find(item.path);
    if (it != app.imageCache.end()) {
      imgId = it->second;
      if (imgId >= 0 && app.images[imgId]) {
        SDL_QueryTexture(app.images[imgId], nullptr, nullptr, &w, &h);
      }
    } else {
      SDL_Texture* tex = IMG_LoadTexture(app.renderer, resolvePath(item.path).c_str());
      if (!tex) {
        std::cerr << "IMG_LoadTexture failed for " << item.path << ": " << IMG_GetError() << "\n";
      } else {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_QueryTexture(tex, nullptr, nullptr, &w, &h);
      }
      imgId = static_cast<int>(app.images.size());
      app.images.push_back(tex);
      app.imageCache[item.path] = imgId;
    }

    app.imagesLoaded++;
    loadedThisFrame++;

    JSValue obj = JS_NewObject(app.ctx);
    JS_SetPropertyStr(app.ctx, obj, "id", JS_NewInt32(app.ctx, imgId));
    JS_SetPropertyStr(app.ctx, obj, "width", JS_NewInt32(app.ctx, w));
    JS_SetPropertyStr(app.ctx, obj, "height", JS_NewInt32(app.ctx, h));
    JSValue res = JS_Call(app.ctx, item.cb, JS_UNDEFINED, 1, &obj);
    if (JS_IsException(res)) dumpJsException(app.ctx);
    JS_FreeValue(app.ctx, res);
    JS_FreeValue(app.ctx, obj);
    JS_FreeValue(app.ctx, item.cb);
  }
}

JSValue js_nativeSceneFillRect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  double x = 0, y = 0, w = 0, h = 0, alpha = 1.0;
  if (argc >= 4) {
    JS_ToFloat64(ctx, &x, argv[0]);
    JS_ToFloat64(ctx, &y, argv[1]);
    JS_ToFloat64(ctx, &w, argv[2]);
    JS_ToFloat64(ctx, &h, argv[3]);
  }
  const char* colStr = (argc >= 5) ? JS_ToCString(ctx, argv[4]) : "black";
  if (argc >= 6) JS_ToFloat64(ctx, &alpha, argv[5]);
  SDL_Color c = parseCssColor(colStr ? colStr : "black");
  if (colStr) JS_FreeCString(ctx, colStr);
  c.a = static_cast<Uint8>(std::clamp(alpha, 0.0, 1.0) * 255.0);

  SDL_SetRenderTarget(gApp->renderer, gApp->sceneTarget);
  SDL_SetRenderDrawBlendMode(gApp->renderer, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(gApp->renderer, c.r, c.g, c.b, c.a);
  SDL_Rect rc = {static_cast<int>(x), static_cast<int>(y), static_cast<int>(w), static_cast<int>(h)};
  SDL_RenderFillRect(gApp->renderer, &rc);
  SDL_SetRenderTarget(gApp->renderer, nullptr);
  return JS_UNDEFINED;
}

JSValue js_nativeSceneDrawImage(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 10) return JS_UNDEFINED;
  int id = -1;
  double sx = 0, sy = 0, sw = 0, sh = 0, dx = 0, dy = 0, dw = 0, dh = 0, alpha = 1.0;
  JS_ToInt32(ctx, &id, argv[0]);
  JS_ToFloat64(ctx, &sx, argv[1]);
  JS_ToFloat64(ctx, &sy, argv[2]);
  JS_ToFloat64(ctx, &sw, argv[3]);
  JS_ToFloat64(ctx, &sh, argv[4]);
  JS_ToFloat64(ctx, &dx, argv[5]);
  JS_ToFloat64(ctx, &dy, argv[6]);
  JS_ToFloat64(ctx, &dw, argv[7]);
  JS_ToFloat64(ctx, &dh, argv[8]);
  JS_ToFloat64(ctx, &alpha, argv[9]);

  if (id < 0 || id >= static_cast<int>(gApp->images.size()) || !gApp->images[id]) {
    return JS_UNDEFINED;
  }
  SDL_Texture* tex = gApp->images[id];
  SDL_SetTextureAlphaMod(tex, static_cast<Uint8>(std::clamp(alpha, 0.0, 1.0) * 255.0));

  SDL_SetRenderTarget(gApp->renderer, gApp->sceneTarget);
  SDL_Rect src = {static_cast<int>(sx), static_cast<int>(sy), static_cast<int>(sw), static_cast<int>(sh)};
  SDL_Rect dst = {static_cast<int>(dx), static_cast<int>(dy), static_cast<int>(dw), static_cast<int>(dh)};
  SDL_RenderCopy(gApp->renderer, tex, &src, &dst);
  SDL_SetRenderTarget(gApp->renderer, nullptr);
  return JS_UNDEFINED;
}

JSValue js_nativeSceneFillText(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 7) return JS_UNDEFINED;
  const char* txt = JS_ToCString(ctx, argv[0]);
  double x = 0, y = 0, alpha = 1.0;
  JS_ToFloat64(ctx, &x, argv[1]);
  JS_ToFloat64(ctx, &y, argv[2]);
  const char* fontStr = JS_ToCString(ctx, argv[3]);
  const char* colStr = JS_ToCString(ctx, argv[4]);
  const char* alignStr = JS_ToCString(ctx, argv[5]);
  JS_ToFloat64(ctx, &alpha, argv[6]);

  SDL_Color c = parseCssColor(colStr ? colStr : "white");
  c.a = static_cast<Uint8>(std::clamp(alpha, 0.0, 1.0) * 255.0);
  int sz = parseFontSize(fontStr ? fontStr : "16px monospace");
  bool centered = alignStr && std::strcmp(alignStr, "center") == 0;

  TTF_Font* font = gApp->getFont(sz);
  SDL_SetRenderTarget(gApp->renderer, gApp->sceneTarget);
  gApp->drawTextLine(gApp->renderer, font, txt ? txt : "", static_cast<int>(x), static_cast<int>(y) - sz / 2, c, centered);
  SDL_SetRenderTarget(gApp->renderer, nullptr);

  if (txt) JS_FreeCString(ctx, txt);
  if (fontStr) JS_FreeCString(ctx, fontStr);
  if (colStr) JS_FreeCString(ctx, colStr);
  if (alignStr) JS_FreeCString(ctx, alignStr);
  return JS_UNDEFINED;
}

JSValue js_nativeSetDialog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const char* s = (argc >= 1) ? JS_ToCString(ctx, argv[0]) : "";
  gApp->dialogText = s ? s : "";
  gApp->dialogChangedMs = SDL_GetTicks64();
  if (s) JS_FreeCString(ctx, s);
  return JS_UNDEFINED;
}

JSValue js_nativeSetChoices(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  gApp->choices.clear();
  gApp->selectedChoice = 0;
  if (argc >= 1 && JS_IsArray(argv[0])) {
    JSValue lenVal = JS_GetPropertyStr(ctx, argv[0], "length");
    uint32_t len = 0;
    JS_ToUint32(ctx, &len, lenVal);
    JS_FreeValue(ctx, lenVal);
    for (uint32_t i = 0; i < len; ++i) {
      JSValue el = JS_GetPropertyUint32(ctx, argv[0], i);
      const char* s = JS_ToCString(ctx, el);
      if (s) {
        gApp->choices.emplace_back(s);
        JS_FreeCString(ctx, s);
      }
      JS_FreeValue(ctx, el);
    }
  }
  return JS_UNDEFINED;
}

JSValue js_nativeSetSoundEnabled(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc >= 1) {
    gApp->soundEnabled = JS_ToBool(ctx, argv[0]) != 0;
    if (!gApp->currentMusicId.empty()) {
      auto it = gApp->sounds.find(gApp->currentMusicId);
      double vol = (gApp->soundEnabled && it != gApp->sounds.end()) ? it->second.volume : 0.0;
      Mix_VolumeMusic(static_cast<int>(std::clamp(vol, 0.0, 1.0) * MIX_MAX_VOLUME));
    }
  }
  return JS_UNDEFINED;
}

// Streaming OGG music via Mix_LoadMUS (instant load, near-zero RAM!)
JSValue js_nativeLoadSound(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 2) return JS_UNDEFINED;
  const char* id = JS_ToCString(ctx, argv[0]);
  const char* rawPath = JS_ToCString(ctx, argv[1]);
  std::string sid = id ? id : "";
  std::string path = rawPath ? rawPath : "";
  if (id) JS_FreeCString(ctx, id);
  if (rawPath) JS_FreeCString(ctx, rawPath);

  if (path.size() > 4 && path.substr(path.size() - 4) == ".mp3") {
    std::string oggPath = path.substr(0, path.size() - 4) + ".ogg";
    std::ifstream test(resolvePath(oggPath));
    if (test.good()) path = oggPath;
  }

  Mix_Music* mus = Mix_LoadMUS(resolvePath(path).c_str());
  if (!mus) {
    std::cerr << "Mix_LoadMUS failed for " << path << ": " << Mix_GetError() << "\n";
  }
  gApp->sounds[sid] = {mus, 1.0};
  return JS_UNDEFINED;
}

JSValue js_nativePlaySound(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 1) return JS_UNDEFINED;
  const char* id = JS_ToCString(ctx, argv[0]);
  std::string sid = id ? id : "";
  if (id) JS_FreeCString(ctx, id);
  auto it = gApp->sounds.find(sid);
  if (it != gApp->sounds.end() && it->second.music) {
    double vol = gApp->soundEnabled ? it->second.volume : 0.0;
    if (gApp->currentMusicId == sid && Mix_PlayingMusic()) {
      Mix_VolumeMusic(static_cast<int>(std::clamp(vol, 0.0, 1.0) * MIX_MAX_VOLUME));
      return JS_UNDEFINED;
    }
    Mix_PlayMusic(it->second.music, -1);
    gApp->currentMusicId = sid;
    Mix_VolumeMusic(static_cast<int>(std::clamp(vol, 0.0, 1.0) * MIX_MAX_VOLUME));
  }
  return JS_UNDEFINED;
}

JSValue js_nativeStopSound(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 1) return JS_UNDEFINED;
  const char* id = JS_ToCString(ctx, argv[0]);
  std::string sid = id ? id : "";
  if (id) JS_FreeCString(ctx, id);
  if (gApp->currentMusicId == sid) {
    Mix_HaltMusic();
    gApp->currentMusicId.clear();
  }
  return JS_UNDEFINED;
}

JSValue js_nativeSetSoundVolume(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if (argc < 2) return JS_UNDEFINED;
  const char* id = JS_ToCString(ctx, argv[0]);
  double vol = 1.0;
  JS_ToFloat64(ctx, &vol, argv[1]);
  std::string sid = id ? id : "";
  if (id) JS_FreeCString(ctx, id);
  auto it = gApp->sounds.find(sid);
  if (it != gApp->sounds.end()) {
    it->second.volume = std::clamp(vol, 0.0, 1.0);
    if (gApp->currentMusicId == sid) {
      double effective = gApp->soundEnabled ? it->second.volume : 0.0;
      Mix_VolumeMusic(static_cast<int>(effective * MIX_MAX_VOLUME));
    }
  }
  return JS_UNDEFINED;
}

bool evalJsFile(JSContext* ctx, const std::string& path) {
  std::string code = readFileText(path);
  if (code.empty()) return false;
  JSValue val = JS_Eval(ctx, code.c_str(), code.size(), path.c_str(), JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(val)) {
    dumpJsException(ctx);
    JS_FreeValue(ctx, val);
    return false;
  }
  JS_FreeValue(ctx, val);
  return true;
}

void callGlobalVoid(JSContext* ctx, const char* name) {
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue fn = JS_GetPropertyStr(ctx, global, name);
  if (JS_IsFunction(ctx, fn)) {
    JSValue res = JS_Call(ctx, fn, global, 0, nullptr);
    if (JS_IsException(res)) dumpJsException(ctx);
    JS_FreeValue(ctx, res);
  }
  JS_FreeValue(ctx, fn);
  JS_FreeValue(ctx, global);
}

bool callGlobalBool(JSContext* ctx, const char* name) {
  bool out = false;
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue fn = JS_GetPropertyStr(ctx, global, name);
  if (JS_IsFunction(ctx, fn)) {
    JSValue res = JS_Call(ctx, fn, global, 0, nullptr);
    if (JS_IsException(res)) {
      dumpJsException(ctx);
    } else {
      out = JS_ToBool(ctx, res) != 0;
    }
    JS_FreeValue(ctx, res);
  }
  JS_FreeValue(ctx, fn);
  JS_FreeValue(ctx, global);
  return out;
}

void callGlobalInt(JSContext* ctx, const char* name, int arg) {
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue fn = JS_GetPropertyStr(ctx, global, name);
  if (JS_IsFunction(ctx, fn)) {
    JSValue jsArg = JS_NewInt32(ctx, arg);
    JSValue res = JS_Call(ctx, fn, global, 1, &jsArg);
    if (JS_IsException(res)) dumpJsException(ctx);
    JS_FreeValue(ctx, res);
    JS_FreeValue(ctx, jsArg);
  }
  JS_FreeValue(ctx, fn);
  JS_FreeValue(ctx, global);
}

void tickTimers(App& app) {
  Uint64 now = SDL_GetTicks64();
  size_t count = app.timers.size();
  for (size_t i = 0; i < count; ++i) {
    if (app.timers[i].cancelled) continue;
    if (now >= app.timers[i].nextFireMs) {
      JSValue fn = JS_DupValue(app.ctx, app.timers[i].fn);
      if (app.timers[i].repeat) {
        app.timers[i].nextFireMs = now + std::max<Uint64>(1, app.timers[i].intervalMs);
      } else {
        app.timers[i].cancelled = true;
      }
      JSValue res = JS_Call(app.ctx, fn, JS_UNDEFINED, 0, nullptr);
      if (JS_IsException(res)) dumpJsException(app.ctx);
      JS_FreeValue(app.ctx, res);
      JS_FreeValue(app.ctx, fn);
    }
  }
  app.timers.erase(
      std::remove_if(app.timers.begin(), app.timers.end(),
                     [&](TimerEntry& t) {
                       if (t.cancelled) {
                         JS_FreeValue(app.ctx, t.fn);
                         return true;
                       }
                       return false;
                     }),
      app.timers.end());
}

void triggerAdvanceOrSelect(App& app) {
  if (app.appState == APP_LOADING) return;
  if (callGlobalBool(app.ctx, "_nativeClickStartOrAdvance")) {
    return;
  }
  if (!app.choices.empty()) {
    callGlobalInt(app.ctx, "_nativeChooseIndex", app.selectedChoice + 1);
  } else {
    callGlobalInt(app.ctx, "_dispatchKey", 32);
  }
}

void drawBeveledScene(SDL_Renderer* r, SDL_Texture* sceneTarget, int dstX, int dstY) {
  const int bx = dstX - 8;
  const int by = dstY - 8;
  const int bw = SCENE_DST_W + 16;
  const int bh = SCENE_DST_H + 16;
  SDL_Rect bevelOuter = {bx, by, bw, bh};
  SDL_SetRenderDrawColor(r, 42, 42, 46, 255);
  SDL_RenderFillRect(r, &bevelOuter);
  SDL_SetRenderDrawColor(r, 128, 128, 136, 255);
  SDL_Rect hlTop = {bx, by, bw, 2};
  SDL_Rect hlLeft = {bx, by, 2, bh};
  SDL_RenderFillRect(r, &hlTop);
  SDL_RenderFillRect(r, &hlLeft);
  SDL_SetRenderDrawColor(r, 18, 18, 20, 255);
  SDL_Rect shBot = {bx, by + bh - 2, bw, 2};
  SDL_Rect shRight = {bx + bw - 2, by, 2, bh};
  SDL_RenderFillRect(r, &shBot);
  SDL_RenderFillRect(r, &shRight);
  SDL_SetRenderDrawColor(r, 16, 16, 18, 255);
  SDL_Rect inTop = {dstX - 2, dstY - 2, SCENE_DST_W + 4, 2};
  SDL_Rect inLeft = {dstX - 2, dstY - 2, 2, SCENE_DST_H + 4};
  SDL_RenderFillRect(r, &inTop);
  SDL_RenderFillRect(r, &inLeft);
  SDL_SetRenderDrawColor(r, 96, 96, 104, 255);
  SDL_Rect inBot = {dstX - 2, dstY + SCENE_DST_H, SCENE_DST_W + 4, 2};
  SDL_Rect inRight = {dstX + SCENE_DST_W, dstY - 2, 2, SCENE_DST_H + 4};
  SDL_RenderFillRect(r, &inBot);
  SDL_RenderFillRect(r, &inRight);

  SDL_Rect sceneDst = {dstX, dstY, SCENE_DST_W, SCENE_DST_H};
  SDL_RenderCopy(r, sceneTarget, nullptr, &sceneDst);
}

void renderFrame(App& app) {
  SDL_Renderer* r = app.renderer;
  SDL_SetRenderTarget(r, nullptr);
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

  // Pure black background matching the web version
  SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
  SDL_RenderClear(r);

  if (app.appState != APP_PLAYING) {
    // Centered 400x400 intro/loading screen; right choices panel is hidden
    drawBeveledScene(r, app.sceneTarget, SCENE_CENTER_X, SCENE_DST_Y);
    if (app.appState == APP_LOADING) {
      // Draw crisp loading status + live progress bar inside the centered panel
      SDL_Rect overlay = {SCENE_CENTER_X, SCENE_DST_Y, SCENE_DST_W, SCENE_DST_H};
      SDL_SetRenderDrawColor(r, 0, 0, 0, 235);
      SDL_RenderFillRect(r, &overlay);

      TTF_Font* fontTitle = app.getFont(20);
      TTF_Font* fontSub = app.getFont(14);
      int cx = SCENE_CENTER_X + SCENE_DST_W / 2;
      int cy = SCENE_DST_Y + SCENE_DST_H / 2;
      app.drawTextLine(r, fontTitle, "Loading interactive comic...", cx, cy - 42, {255, 165, 0, 255}, true);

      int total = std::max(1, app.totalImagesQueued);
      int pct = std::min(100, (app.imagesLoaded * 100) / total);
      std::string status = "Loading assets: " + std::to_string(app.imagesLoaded) +
                           " / " + std::to_string(total) + " (" + std::to_string(pct) + "%)";
      app.drawTextLine(r, fontSub, status, cx, cy - 8, {205, 205, 215, 255}, true);

      // Progress bar
      SDL_Rect barBg = {cx - 130, cy + 24, 260, 16};
      SDL_SetRenderDrawColor(r, 32, 32, 36, 255);
      SDL_RenderFillRect(r, &barBg);
      SDL_Rect barFill = {cx - 128, cy + 26, (256 * pct) / 100, 12};
      SDL_SetRenderDrawColor(r, 255, 165, 0, 255);
      SDL_RenderFillRect(r, &barFill);
      SDL_SetRenderDrawColor(r, 140, 140, 150, 255);
      SDL_RenderDrawRect(r, &barBg);
    }
    SDL_RenderPresent(r);
    return;
  }

  // PLAYING state: 1:1 400x400 beveled scene on left + pure-black dialog/choices on right
  drawBeveledScene(r, app.sceneTarget, SCENE_PLAY_X, SCENE_DST_Y);

  SDL_Rect panelRc = {PANEL_X, PANEL_Y, PANEL_W, PANEL_H};
  SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
  SDL_RenderFillRect(r, &panelRc);

  TTF_Font* fontText = app.getFont(15);
  TTF_Font* fontSpeaker = app.getFont(16);
  TTF_Font* fontChoice = app.getFont(14);
  TTF_Font* fontSmall = app.getFont(12);

  Uint64 elapsed = SDL_GetTicks64() - app.dialogChangedMs;
  Uint8 alpha = static_cast<Uint8>(std::min<Uint64>(255, elapsed * 255 / 260));

  int curY = PANEL_Y + 18;
  const int textPadX = PANEL_X + 16;
  const int textMaxW = PANEL_W - 32;

  if (!app.dialogText.empty()) {
    std::string speaker;
    std::string body = app.dialogText;
    auto colonPos = app.dialogText.find(':');
    if (colonPos != std::string::npos && colonPos > 0 && colonPos < 26) {
      speaker = app.dialogText.substr(0, colonPos + 1);
      body = app.dialogText.substr(colonPos + 1);
      while (!body.empty() && body[0] == ' ') body.erase(body.begin());
    }

    if (!speaker.empty()) {
      app.drawTextLine(r, fontSpeaker, speaker, textPadX, curY, {255, 180, 72, alpha});
      curY += 26;
    }

    auto lines = app.wrapLines(fontText, body, textMaxW);
    for (const auto& ln : lines) {
      app.drawTextLine(r, fontText, ln, textPadX, curY, {242, 242, 246, alpha});
      curY += 23;
    }
  }

  // Render choices
  app.choiceRects.clear();
  if (!app.choices.empty()) {
    int choiceY = std::max(curY + 16, PANEL_Y + 175);
    for (size_t i = 0; i < app.choices.size(); ++i) {
      auto wrapped = app.wrapLines(fontChoice, app.choices[i], textMaxW - 20);
      if (wrapped.empty()) wrapped.push_back(app.choices[i]);
      int boxH = static_cast<int>(wrapped.size()) * 20 + 14;
      SDL_Rect btnRc = {textPadX, choiceY, textMaxW, boxH};
      app.choiceRects.push_back(btnRc);

      bool sel = (static_cast<int>(i) == app.selectedChoice);
      if (sel) {
        SDL_SetRenderDrawColor(r, 62, 74, 96, 255);
        SDL_RenderFillRect(r, &btnRc);
        SDL_SetRenderDrawColor(r, 255, 185, 75, 255);
        SDL_RenderDrawRect(r, &btnRc);
      } else {
        SDL_SetRenderDrawColor(r, 38, 38, 45, 255);
        SDL_RenderFillRect(r, &btnRc);
        SDL_SetRenderDrawColor(r, 82, 82, 92, 255);
        SDL_RenderDrawRect(r, &btnRc);
      }

      int ly = choiceY + 7;
      for (const auto& ln : wrapped) {
        SDL_Color tc = sel ? SDL_Color{255, 255, 255, 255} : SDL_Color{212, 212, 220, 255};
        app.drawTextLine(r, fontChoice, ln, textPadX + 10, ly, tc);
        ly += 20;
      }
      choiceY += boxH + 8;
    }
  }

  // Footer bar: hint + Sound toggle button
  SDL_SetRenderDrawColor(r, 48, 48, 56, 255);
  SDL_RenderDrawLine(r, PANEL_X + 10, PANEL_Y + PANEL_H - 42, PANEL_X + PANEL_W - 10, PANEL_Y + PANEL_H - 42);

#ifdef __vita__
  std::string hint = app.choices.empty() ? "Cross / Touch to continue" : "D-Pad + Cross or Touch";
#else
  std::string hint = app.choices.empty() ? "Space / Click to continue" : "Up/Down + Enter or Click";
#endif
  app.drawTextLine(r, fontSmall, hint, textPadX, PANEL_Y + PANEL_H - 28, {150, 150, 162, 255});

  SDL_SetRenderDrawColor(r, app.soundEnabled ? 46 : 70, app.soundEnabled ? 72 : 42, app.soundEnabled ? 54 : 44, 255);
  SDL_RenderFillRect(r, &app.soundBtnRect);
  SDL_SetRenderDrawColor(r, 120, 120, 132, 255);
  SDL_RenderDrawRect(r, &app.soundBtnRect);
  app.drawTextLine(
      r,
      fontSmall,
      app.soundEnabled ? "Sound: ON" : "Sound: OFF",
      app.soundBtnRect.x + app.soundBtnRect.w / 2,
      app.soundBtnRect.y + 5,
      {235, 235, 240, 255},
      true);

  SDL_RenderPresent(r);
}

} // namespace

int main(int, char**) {
#ifdef __vita__
  sceIoMkdir("ux0:data/ICOMIC1", 0777);
  std::freopen("ux0:data/ICOMIC1/output.log", "w", stderr);
  SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#endif
  App app;
  gApp = &app;

  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0) {
    std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
    return 1;
  }
  IMG_Init(IMG_INIT_PNG);
  TTF_Init();
  if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 2048) < 0) {
    std::cerr << "Mix_OpenAudio warning: " << Mix_GetError() << "\n";
  }

  Uint32 winFlags = SDL_WINDOW_SHOWN;
#ifdef __vita__
  winFlags |= SDL_WINDOW_FULLSCREEN;
#endif
  app.window = SDL_CreateWindow("Adalais in the Classroom",
                                SDL_WINDOWPOS_CENTERED,
                                SDL_WINDOWPOS_CENTERED,
                                WIN_W,
                                WIN_H,
                                winFlags);
#ifndef __vita__
  if (SDL_Surface* iconSurf = IMG_Load(resolvePath("icon0.png").c_str())) {
    SDL_SetWindowIcon(app.window, iconSurf);
    SDL_FreeSurface(iconSurf);
  }
#endif
  app.renderer = SDL_CreateRenderer(
      app.window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  app.sceneTarget = SDL_CreateTexture(
      app.renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, SCENE_LOGICAL, SCENE_LOGICAL);

  if (SDL_NumJoysticks() > 0 && SDL_IsGameController(0)) {
    app.controller = SDL_GameControllerOpen(0);
  }

  // Initialize QuickJS runtime + bindings
  app.rt = JS_NewRuntime();
  app.ctx = JS_NewContext(app.rt);
  JSValue global = JS_GetGlobalObject(app.ctx);
  auto bindFn = [&](const char* name, JSCFunction* fn, int argc) {
    JS_SetPropertyStr(app.ctx, global, name, JS_NewCFunction(app.ctx, fn, name, argc));
  };
  bindFn("_nativeLog", js_nativeLog, 2);
  bindFn("setTimeout", js_setTimeout, 2);
  bindFn("setInterval", js_setInterval, 2);
  bindFn("clearTimeout", js_clearTimer, 1);
  bindFn("clearInterval", js_clearTimer, 1);
  bindFn("_nativeSetAppState", js_nativeSetAppState, 1);
  bindFn("_nativeQueueImage", js_nativeQueueImage, 2);
  bindFn("_nativeSceneFillRect", js_nativeSceneFillRect, 6);
  bindFn("_nativeSceneDrawImage", js_nativeSceneDrawImage, 10);
  bindFn("_nativeSceneFillText", js_nativeSceneFillText, 7);
  bindFn("_nativeSetDialog", js_nativeSetDialog, 1);
  bindFn("_nativeSetChoices", js_nativeSetChoices, 1);
  bindFn("_nativeSetSoundEnabled", js_nativeSetSoundEnabled, 1);
  bindFn("_nativeLoadSound", js_nativeLoadSound, 2);
  bindFn("_nativePlaySound", js_nativePlaySound, 1);
  bindFn("_nativeStopSound", js_nativeStopSound, 1);
  bindFn("_nativeSetSoundVolume", js_nativeSetSoundVolume, 2);
  JS_FreeValue(app.ctx, global);

  if (!evalJsFile(app.ctx, "shim.js") ||
      !evalJsFile(app.ctx, "comic.js") ||
      !evalJsFile(app.ctx, "main.compiled.js")) {
    std::cerr << "Failed to load JS scripts.\n";
    return 1;
  }
  callGlobalVoid(app.ctx, "_postInitNative");

  while (app.running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) {
        app.running = false;
      } else if (e.type == SDL_KEYDOWN) {
        SDL_Keycode k = e.key.keysym.sym;
        if (k == SDLK_ESCAPE) {
          app.running = false;
        } else if (k == SDLK_m && app.appState == APP_PLAYING) {
          callGlobalVoid(app.ctx, "_nativeToggleSound");
        } else if (k == SDLK_UP && app.appState == APP_PLAYING && !app.choices.empty()) {
          app.selectedChoice = (app.selectedChoice - 1 + static_cast<int>(app.choices.size())) %
                               static_cast<int>(app.choices.size());
        } else if (k == SDLK_DOWN && app.appState == APP_PLAYING && !app.choices.empty()) {
          app.selectedChoice = (app.selectedChoice + 1) % static_cast<int>(app.choices.size());
        } else if (k == SDLK_RETURN || k == SDLK_SPACE) {
          triggerAdvanceOrSelect(app);
        } else if (k >= SDLK_1 && k <= SDLK_9 && app.appState == APP_PLAYING && !app.choices.empty()) {
          int idx = static_cast<int>(k - SDLK_1);
          if (idx < static_cast<int>(app.choices.size())) {
            callGlobalInt(app.ctx, "_nativeChooseIndex", idx + 1);
          }
        }
      } else if (e.type == SDL_MOUSEMOTION && app.appState == APP_PLAYING) {
        SDL_Point pt = {e.motion.x, e.motion.y};
        for (size_t i = 0; i < app.choiceRects.size(); ++i) {
          if (SDL_PointInRect(&pt, &app.choiceRects[i])) {
            app.selectedChoice = static_cast<int>(i);
          }
        }
      } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        SDL_Point pt = {e.button.x, e.button.y};
        if (app.appState == APP_PLAYING && SDL_PointInRect(&pt, &app.soundBtnRect)) {
          callGlobalVoid(app.ctx, "_nativeToggleSound");
        } else if (app.appState == APP_PLAYING && !app.choices.empty()) {
          for (size_t i = 0; i < app.choiceRects.size(); ++i) {
            if (SDL_PointInRect(&pt, &app.choiceRects[i])) {
              callGlobalInt(app.ctx, "_nativeChooseIndex", static_cast<int>(i) + 1);
              break;
            }
          }
        } else {
          triggerAdvanceOrSelect(app);
        }
      } else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
        Uint8 b = e.cbutton.button;
        if (b == SDL_CONTROLLER_BUTTON_DPAD_UP && app.appState == APP_PLAYING && !app.choices.empty()) {
          app.selectedChoice = (app.selectedChoice - 1 + static_cast<int>(app.choices.size())) %
                               static_cast<int>(app.choices.size());
        } else if (b == SDL_CONTROLLER_BUTTON_DPAD_DOWN && app.appState == APP_PLAYING && !app.choices.empty()) {
          app.selectedChoice = (app.selectedChoice + 1) % static_cast<int>(app.choices.size());
        } else if (b == SDL_CONTROLLER_BUTTON_A) {
          triggerAdvanceOrSelect(app);
        } else if (b == SDL_CONTROLLER_BUTTON_BACK && app.appState == APP_PLAYING) {
          callGlobalVoid(app.ctx, "_nativeToggleSound");
        }
      } else if (e.type == SDL_CONTROLLERAXISMOTION && e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
        static int stickYDir = 0;
        if (e.caxis.value < -12000) {
          if (stickYDir != -1 && app.appState == APP_PLAYING && !app.choices.empty()) {
            app.selectedChoice = (app.selectedChoice - 1 + static_cast<int>(app.choices.size())) %
                                 static_cast<int>(app.choices.size());
          }
          stickYDir = -1;
        } else if (e.caxis.value > 12000) {
          if (stickYDir != 1 && app.appState == APP_PLAYING && !app.choices.empty()) {
            app.selectedChoice = (app.selectedChoice + 1) % static_cast<int>(app.choices.size());
          }
          stickYDir = 1;
        } else {
          stickYDir = 0;
        }
      }
#ifdef __vita__
      else if (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION) {
        const SDL_TouchID frontTouch = SDL_GetTouchDevice(0);
        if (SDL_GetNumTouchDevices() == 0 || e.tfinger.touchId == frontTouch) {
          SDL_Point pt = {
              static_cast<int>(e.tfinger.x * WIN_W),
              static_cast<int>(e.tfinger.y * WIN_H),
          };
          if (app.appState == APP_PLAYING) {
            for (size_t i = 0; i < app.choiceRects.size(); ++i) {
              if (SDL_PointInRect(&pt, &app.choiceRects[i])) {
                app.selectedChoice = static_cast<int>(i);
              }
            }
          }
          if (e.type == SDL_FINGERDOWN) {
            if (app.appState == APP_PLAYING && SDL_PointInRect(&pt, &app.soundBtnRect)) {
              callGlobalVoid(app.ctx, "_nativeToggleSound");
            } else if (app.appState == APP_PLAYING && !app.choices.empty()) {
              for (size_t i = 0; i < app.choiceRects.size(); ++i) {
                if (SDL_PointInRect(&pt, &app.choiceRects[i])) {
                  callGlobalInt(app.ctx, "_nativeChooseIndex", static_cast<int>(i) + 1);
                  break;
                }
              }
            } else {
              triggerAdvanceOrSelect(app);
            }
          }
        }
      }
#endif
    }

    processPendingImages(app);
    tickTimers(app);
    renderFrame(app);
    SDL_Delay(1);
  }

  for (auto& item : app.pendingImages) JS_FreeValue(app.ctx, item.cb);
  for (auto& t : app.timers) JS_FreeValue(app.ctx, t.fn);
  JS_FreeContext(app.ctx);
  JS_FreeRuntime(app.rt);
  Mix_HaltMusic();
  for (auto& [k, s] : app.sounds) {
    if (s.music) Mix_FreeMusic(s.music);
  }
  for (auto* tex : app.images) {
    if (tex) SDL_DestroyTexture(tex);
  }
  for (auto& [sz, f] : app.fonts) TTF_CloseFont(f);
  if (app.controller) SDL_GameControllerClose(app.controller);
  SDL_DestroyTexture(app.sceneTarget);
  SDL_DestroyRenderer(app.renderer);
  SDL_DestroyWindow(app.window);
  Mix_Quit();
  TTF_Quit();
  IMG_Quit();
  SDL_Quit();
  return 0;
}
