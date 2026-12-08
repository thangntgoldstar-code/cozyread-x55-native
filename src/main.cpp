#include "App.hpp"

#include <SDL.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

cozy::HandheldButton mapControllerButton(uint8_t btn) {
  switch (btn) {
    case SDL_CONTROLLER_BUTTON_A:             return cozy::HandheldButton::B; // South -> X55 B
    case SDL_CONTROLLER_BUTTON_B:             return cozy::HandheldButton::A; // East  -> X55 A
    case SDL_CONTROLLER_BUTTON_X:             return cozy::HandheldButton::Y; // West  -> X55 Y
    case SDL_CONTROLLER_BUTTON_Y:             return cozy::HandheldButton::X; // North -> X55 X
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  return cozy::HandheldButton::L1;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return cozy::HandheldButton::R1;
    case SDL_CONTROLLER_BUTTON_BACK:          return cozy::HandheldButton::SELECT;
    case SDL_CONTROLLER_BUTTON_START:         return cozy::HandheldButton::START;
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK:    return cozy::HandheldButton::R3;
    case SDL_CONTROLLER_BUTTON_DPAD_UP:       return cozy::HandheldButton::UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     return cozy::HandheldButton::DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:     return cozy::HandheldButton::LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    return cozy::HandheldButton::RIGHT;
    default:                                  return cozy::HandheldButton::COUNT;
  }
}

cozy::HandheldButton mapRawJoyButton(uint8_t btn) {
  switch (btn) {
    case 0:  return cozy::HandheldButton::B;
    case 1:  return cozy::HandheldButton::A;
    case 2:  return cozy::HandheldButton::Y;
    case 3:  return cozy::HandheldButton::X;
    case 4:  return cozy::HandheldButton::L1;
    case 5:  return cozy::HandheldButton::R1;
    case 6:  return cozy::HandheldButton::L2;
    case 7:  return cozy::HandheldButton::R2;
    case 8:  return cozy::HandheldButton::SELECT;
    case 9:  return cozy::HandheldButton::START;
    case 11: return cozy::HandheldButton::R3;
    case 12: return cozy::HandheldButton::UP;
    case 13: return cozy::HandheldButton::DOWN;
    case 14: return cozy::HandheldButton::LEFT;
    case 15: return cozy::HandheldButton::RIGHT;
    default: return cozy::HandheldButton::COUNT;
  }
}

cozy::HandheldButton mapKeyboardKey(const SDL_Keysym& ks) {
  SDL_Keycode sym = ks.sym;
  if (sym == SDLK_UP || sym == SDLK_w) return cozy::HandheldButton::UP;
  if (sym == SDLK_DOWN || sym == SDLK_s) return cozy::HandheldButton::DOWN;
  if (sym == SDLK_LEFT || sym == SDLK_a) return cozy::HandheldButton::LEFT;
  if (sym == SDLK_RIGHT || sym == SDLK_d) return cozy::HandheldButton::RIGHT;
  if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_SPACE) return cozy::HandheldButton::A;
  if (sym == SDLK_ESCAPE || sym == SDLK_BACKSPACE) return cozy::HandheldButton::B;
  if (sym == SDLK_x) return cozy::HandheldButton::X;
  if (sym == SDLK_y) return cozy::HandheldButton::Y;
  if (sym == SDLK_q || sym == SDLK_LEFTBRACKET) return cozy::HandheldButton::L1;
  if (sym == SDLK_e || sym == SDLK_RIGHTBRACKET) return cozy::HandheldButton::R1;
  if (sym == SDLK_1) return cozy::HandheldButton::L2;
  if (sym == SDLK_2) return cozy::HandheldButton::R2;
  if (sym == SDLK_z) return cozy::HandheldButton::R3;
  if (sym == SDLK_LSHIFT || sym == SDLK_RSHIFT) return cozy::HandheldButton::SELECT;
  if (sym == SDLK_TAB) return cozy::HandheldButton::START;
  return cozy::HandheldButton::COUNT;
}

bool isDirButton(cozy::HandheldButton b) {
  return b == cozy::HandheldButton::UP || b == cozy::HandheldButton::DOWN ||
         b == cozy::HandheldButton::LEFT || b == cozy::HandheldButton::RIGHT;
}

} // namespace

int main(int argc, char** argv) {
  std::string portDir;
  std::string booksDir;

  if (const char* envPort = std::getenv("COZYREAD_PORT_DIR")) portDir = envPort;
  if (const char* envBooks = std::getenv("COZYREAD_BOOKS_DIR")) booksDir = envBooks;

  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--port-dir" && i + 1 < argc) {
      portDir = argv[++i];
    } else if (arg == "--books-dir" && i + 1 < argc) {
      booksDir = argv[++i];
    }
  }

  std::error_code ec;
  if (portDir.empty()) {
    portDir = fs::current_path(ec).string();
    if (portDir.empty()) portDir = ".";
  }
  if (booksDir.empty()) {
    if (fs::exists("/storage/roms/books", ec)) booksDir = "/storage/roms/books";
    else booksDir = (fs::path(portDir) / "books").string();
  }

  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");

  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }

  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

  bool handheldFullscreen = (std::getenv("COZYREAD_PORT_DIR") != nullptr);
  if (const char* vd = SDL_GetCurrentVideoDriver()) {
    std::string vds = vd;
    if (vds == "wayland" || vds == "kmsdrm" || vds == "KMSDRM") {
      handheldFullscreen = true;
    }
  }

  uint32_t winFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN;
  if (handheldFullscreen) {
    winFlags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
  } else {
    winFlags |= SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
  }

  SDL_Window* window = SDL_CreateWindow("CozyRead X55",
                                        SDL_WINDOWPOS_CENTERED,
                                        SDL_WINDOWPOS_CENTERED,
                                        1280,
                                        720,
                                        winFlags);
  if (!window) {
    std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }

  if (handheldFullscreen) {
    SDL_ShowCursor(SDL_DISABLE);
  }

  SDL_GLContext glCtx = SDL_GL_CreateContext(window);
  if (!glCtx) {
    std::fprintf(stderr, "SDL_GL_CreateContext (GLES2) failed: %s\n", SDL_GetError());
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  SDL_GL_MakeCurrent(window, glCtx);
  SDL_GL_SetSwapInterval(1);

  std::unordered_map<SDL_JoystickID, SDL_GameController*> controllers;
  std::unordered_map<SDL_JoystickID, SDL_Joystick*> rawJoysticks;

  auto openDevice = [&](int devIdx) {
    if (SDL_IsGameController(devIdx)) {
      if (SDL_GameController* gc = SDL_GameControllerOpen(devIdx)) {
        SDL_Joystick* js = SDL_GameControllerGetJoystick(gc);
        SDL_JoystickID jid = SDL_JoystickInstanceID(js);
        controllers[jid] = gc;
      }
    } else {
      if (SDL_Joystick* js = SDL_JoystickOpen(devIdx)) {
        SDL_JoystickID jid = SDL_JoystickInstanceID(js);
        rawJoysticks[jid] = js;
      }
    }
  };

  for (int i = 0; i < SDL_NumJoysticks(); ++i) {
    openDevice(i);
  }

  cozy::App app;
  if (!app.init(portDir, booksDir)) {
    std::fprintf(stderr, "CozyRead App::init failed\n");
    for (auto& kv : controllers) SDL_GameControllerClose(kv.second);
    for (auto& kv : rawJoysticks) SDL_JoystickClose(kv.second);
    SDL_GL_DeleteContext(glCtx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }

  int fbW = 1280, fbH = 720;
  SDL_GL_GetDrawableSize(window, &fbW, &fbH);
  app.onViewportResized(fbW, fbH);

  SDL_DisplayMode dispMode{};
  int dispIdx = SDL_GetWindowDisplayIndex(window);
  if (dispIdx >= 0 && SDL_GetCurrentDisplayMode(dispIdx, &dispMode) == 0 && dispMode.refresh_rate > 0) {
    app.setDisplayRefreshHz(dispMode.refresh_rate);
  } else {
    app.setDisplayRefreshHz(60);
  }

  uint32_t wakeEventType = SDL_RegisterEvents(1);
  app.setWorkerWakeCallback([wakeEventType]() {
    if (wakeEventType != static_cast<uint32_t>(-1)) {
      SDL_Event wakeEv{};
      wakeEv.type = wakeEventType;
      SDL_PushEvent(&wakeEv);
    }
  });

  bool l2TrigDown = false;
  bool r2TrigDown = false;
  cozy::HandheldButton heldDpad = cozy::HandheldButton::COUNT;
  float heldDpadTime = 0.0f;
  float heldDpadRepeat = 0.0f;

  cozy::HandheldButton activeAnalogDir = cozy::HandheldButton::COUNT;
  float analogRepeatTimer = 0.0f;

  uint64_t prevCounter = SDL_GetPerformanceCounter();
  const double perfFreq = static_cast<double>(SDL_GetPerformanceFrequency());
  float fpsWindowSec = 0.0f;
  int fpsFrameCount = 0;

  bool running = true;
  while (running && !app.shouldQuit()) {
    SDL_Event ev;
    bool hasQueuedEv = false;
    if (!app.needsContinuousRender()) {
      int waitMs = (heldDpad == cozy::HandheldButton::COUNT &&
                    activeAnalogDir == cozy::HandheldButton::COUNT)
                       ? app.recommendedWaitMs()
                       : 12;
      if (waitMs > 0) {
        hasQueuedEv = (SDL_WaitEventTimeout(&ev, waitMs) != 0);
      }
    }

    uint64_t curCounter = SDL_GetPerformanceCounter();
    float realDt = static_cast<float>((curCounter - prevCounter) / perfFreq);
    prevCounter = curCounter;
    realDt = std::clamp(realDt, 0.0f, 2.0f);
    float dt = std::min(realDt, 0.05f);
    bool dpadJustPressed = false;

    while (hasQueuedEv || SDL_PollEvent(&ev)) {
      hasQueuedEv = false;
      if (ev.type == wakeEventType) {
        app.markNeedsRender(0.05f);
        continue;
      }
      switch (ev.type) {
        case SDL_QUIT:
          running = false;
          break;

        case SDL_WINDOWEVENT:
          if (ev.window.event == SDL_WINDOWEVENT_RESIZED ||
              ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
            SDL_GL_GetDrawableSize(window, &fbW, &fbH);
            app.onViewportResized(fbW, fbH);
          }
          break;

        case SDL_CONTROLLERDEVICEADDED:
          openDevice(ev.cdevice.which);
          break;

        case SDL_CONTROLLERDEVICEREMOVED: {
          auto it = controllers.find(ev.cdevice.which);
          if (it != controllers.end()) {
            SDL_GameControllerClose(it->second);
            controllers.erase(it);
          }
          break;
        }

        case SDL_JOYDEVICEADDED:
          if (!SDL_IsGameController(ev.jdevice.which)) {
            openDevice(ev.jdevice.which);
          }
          break;

        case SDL_JOYDEVICEREMOVED: {
          auto it = rawJoysticks.find(ev.jdevice.which);
          if (it != rawJoysticks.end()) {
            SDL_JoystickClose(it->second);
            rawJoysticks.erase(it);
          }
          break;
        }

        case SDL_CONTROLLERBUTTONDOWN: {
          cozy::HandheldButton btn = mapControllerButton(ev.cbutton.button);
          if (btn != cozy::HandheldButton::COUNT) {
            app.onButtonDown(btn);
            if (isDirButton(btn)) {
              heldDpad = btn;
              heldDpadTime = 0.0f;
              heldDpadRepeat = 0.0f;
              dpadJustPressed = true;
            }
          }
          break;
        }

        case SDL_CONTROLLERBUTTONUP: {
          cozy::HandheldButton btn = mapControllerButton(ev.cbutton.button);
          if (btn != cozy::HandheldButton::COUNT) {
            app.onButtonUp(btn);
            if (btn == heldDpad) heldDpad = cozy::HandheldButton::COUNT;
          }
          break;
        }

        case SDL_CONTROLLERAXISMOTION: {
          if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) {
            bool pressed = (ev.caxis.value > 16384);
            if (pressed && !l2TrigDown) {
              l2TrigDown = true;
              app.onButtonDown(cozy::HandheldButton::L2);
            } else if (!pressed && l2TrigDown && ev.caxis.value < 10000) {
              l2TrigDown = false;
              app.onButtonUp(cozy::HandheldButton::L2);
            }
          } else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
            bool pressed = (ev.caxis.value > 16384);
            if (pressed && !r2TrigDown) {
              r2TrigDown = true;
              app.onButtonDown(cozy::HandheldButton::R2);
            } else if (!pressed && r2TrigDown && ev.caxis.value < 10000) {
              r2TrigDown = false;
              app.onButtonUp(cozy::HandheldButton::R2);
            }
          }
          break;
        }

        case SDL_JOYBUTTONDOWN: {
          if (rawJoysticks.count(ev.jbutton.which)) {
            cozy::HandheldButton btn = mapRawJoyButton(ev.jbutton.button);
            if (btn != cozy::HandheldButton::COUNT) {
              app.onButtonDown(btn);
              if (isDirButton(btn)) {
                heldDpad = btn;
                heldDpadTime = 0.0f;
                heldDpadRepeat = 0.0f;
                dpadJustPressed = true;
              }
            }
          }
          break;
        }

        case SDL_JOYBUTTONUP: {
          if (rawJoysticks.count(ev.jbutton.which)) {
            cozy::HandheldButton btn = mapRawJoyButton(ev.jbutton.button);
            if (btn != cozy::HandheldButton::COUNT) {
              app.onButtonUp(btn);
              if (btn == heldDpad) heldDpad = cozy::HandheldButton::COUNT;
            }
          }
          break;
        }

        case SDL_JOYHATMOTION: {
          if (rawJoysticks.count(ev.jhat.which)) {
            cozy::HandheldButton btn = cozy::HandheldButton::COUNT;
            if (ev.jhat.value & SDL_HAT_UP) btn = cozy::HandheldButton::UP;
            else if (ev.jhat.value & SDL_HAT_DOWN) btn = cozy::HandheldButton::DOWN;
            else if (ev.jhat.value & SDL_HAT_LEFT) btn = cozy::HandheldButton::LEFT;
            else if (ev.jhat.value & SDL_HAT_RIGHT) btn = cozy::HandheldButton::RIGHT;
            if (btn != cozy::HandheldButton::COUNT) {
              if (btn != heldDpad) {
                app.onButtonDown(btn);
                heldDpad = btn;
                heldDpadTime = 0.0f;
                heldDpadRepeat = 0.0f;
                dpadJustPressed = true;
              }
            } else {
              if (heldDpad != cozy::HandheldButton::COUNT) {
                app.onButtonUp(heldDpad);
              }
              heldDpad = cozy::HandheldButton::COUNT;
            }
          }
          break;
        }

        case SDL_KEYDOWN: {
          if (ev.key.repeat) break;
          if (app.isSearchOpen()) {
            SDL_Keycode sym = ev.key.keysym.sym;
            if (sym == SDLK_BACKSPACE) { app.onTextChar('\b'); break; }
            if (sym == SDLK_SPACE) { app.onTextChar(' '); break; }
            if (sym >= SDLK_a && sym <= SDLK_z && !(ev.key.keysym.mod & (KMOD_CTRL | KMOD_ALT))) {
              app.onTextChar(static_cast<char>('A' + (sym - SDLK_a)));
              break;
            }
            if (sym >= SDLK_0 && sym <= SDLK_9 && !(ev.key.keysym.mod & (KMOD_CTRL | KMOD_ALT))) {
              app.onTextChar(static_cast<char>('0' + (sym - SDLK_0)));
              break;
            }
          }
          cozy::HandheldButton btn = mapKeyboardKey(ev.key.keysym);
          if (btn != cozy::HandheldButton::COUNT) {
            app.onButtonDown(btn);
          }
          break;
        }

        case SDL_KEYUP: {
          cozy::HandheldButton btn = mapKeyboardKey(ev.key.keysym);
          if (btn != cozy::HandheldButton::COUNT) {
            app.onButtonUp(btn);
          }
          break;
        }
      }
    }

    // D-Pad gentle hold repeat after initial 300ms delay
    if (heldDpad != cozy::HandheldButton::COUNT && !dpadJustPressed) {
      heldDpadTime += dt;
      if (heldDpadTime >= 0.30f) {
        heldDpadRepeat += dt;
        if (heldDpadRepeat >= 0.14f) {
          heldDpadRepeat = 0.0f;
          app.onButtonDown(heldDpad);
        }
      }
    }

    // Left Analog Stick polling (deadzone 0.58 & repeat delay 220ms matching App.tsx)
    int16_t axX = 0, axY = 0;
    for (const auto& kv : controllers) {
      int16_t x = SDL_GameControllerGetAxis(kv.second, SDL_CONTROLLER_AXIS_LEFTX);
      int16_t y = SDL_GameControllerGetAxis(kv.second, SDL_CONTROLLER_AXIS_LEFTY);
      if (std::abs(x) > std::abs(axX)) axX = x;
      if (std::abs(y) > std::abs(axY)) axY = y;
    }
    if (controllers.empty()) {
      for (const auto& kv : rawJoysticks) {
        int16_t x = SDL_JoystickGetAxis(kv.second, 0);
        int16_t y = SDL_JoystickGetAxis(kv.second, 1);
        if (std::abs(x) > std::abs(axX)) axX = x;
        if (std::abs(y) > std::abs(axY)) axY = y;
      }
    }

    float fx = static_cast<float>(axX) / 32768.0f;
    float fy = static_cast<float>(axY) / 32768.0f;
    cozy::HandheldButton stickDir = cozy::HandheldButton::COUNT;
    if (std::fabs(fx) > std::fabs(fy)) {
      if (fx < -0.58f) stickDir = cozy::HandheldButton::LEFT;
      else if (fx > 0.58f) stickDir = cozy::HandheldButton::RIGHT;
    } else {
      if (fy < -0.58f) stickDir = cozy::HandheldButton::UP;
      else if (fy > 0.58f) stickDir = cozy::HandheldButton::DOWN;
    }

    if (stickDir != cozy::HandheldButton::COUNT) {
      if (stickDir != activeAnalogDir) {
        activeAnalogDir = stickDir;
        analogRepeatTimer = 0.0f;
        app.onButtonDown(stickDir);
      } else {
        analogRepeatTimer += dt;
        if (analogRepeatTimer >= 0.220f) {
          analogRepeatTimer = 0.0f;
          app.onButtonDown(stickDir);
        }
      }
    } else {
      activeAnalogDir = cozy::HandheldButton::COUNT;
      analogRepeatTimer = 0.0f;
    }

    app.update(realDt);
    if (app.shouldRenderFrame()) {
      app.render();
      SDL_GL_SwapWindow(window);
      fpsFrameCount++;
    }

    fpsWindowSec += realDt;
    if (fpsWindowSec >= 1.0f) {
      int measuredFps = static_cast<int>(std::llround(static_cast<double>(fpsFrameCount) / fpsWindowSec));
      app.setMeasuredUiFps(measuredFps);
      fpsWindowSec = 0.0f;
      fpsFrameCount = 0;
    }
  }

  app.setWorkerWakeCallback(nullptr);
  app.shutdown();
  for (auto& kv : controllers) SDL_GameControllerClose(kv.second);
  for (auto& kv : rawJoysticks) SDL_JoystickClose(kv.second);
  SDL_GL_DeleteContext(glCtx);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
