#include "Host.h"

#include "tjsCommHead.h"

#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

#include "Application.h"
#include "EventIntf.h"
#include "HostFrame.h"
#include "HostLifecycle.h"
#include "InputModifiers.h"
#include "InputState.h"
#include "MenuItemImpl.h"
#include "MsgI18n.h"
#include "MsgIntf.h"
#include "NativeDialogs.h"
#include "Platform.h"
#include "RenderHost.h"
#include "RenderManager.h"
#include "SdlGpu.h"
#include "SysInitIntf.h"
#include "TVPDialog.h"
#include "TVPLog.h"
#include "TexturePresentation.h"
#include "TickCount.h"
#include "TimerIntf.h"
#include "VideoPresentation.h"
#include "VirtualClock.h"
#include "WaveMixer.h"
#include "WindowImpl.h"
#include "WindowIntf.h"
#include "WindowLayer.h"
#include "launch/DesktopLaunch.h"
#include "log/TVPInitLog.h"
#include "services/LocalHostServices.h"
#include "settings/Settings.h"

namespace krkr::core {
    namespace {
        // The engine has a thread of its own, and only one of the two runs at a time.
        //
        // Why: a window that waits for an answer keeps the engine in the middle of a script, and meanwhile the front
        // end goes on asking for pictures.
        struct Turns {
            std::mutex mutex;
            std::condition_variable changed;
            bool isOfEngine = false;
            bool isOver = false;
        };

        // Why these are never destroyed: threads of the engine still run when the program ends.
        Turns &turns = *new Turns;
        Input &input = *new Input;
        Output &output = *new Output;
        std::string &systemFolder = *new std::string;
        bool wantsClose = false;

        void PassToEngine() {
            std::unique_lock lock(turns.mutex);
            if(turns.isOver)
                return;
            turns.isOfEngine = true;
            turns.changed.notify_all();
            turns.changed.wait(lock, [] { return !turns.isOfEngine; });
        }

        void PassToFront() {
            std::unique_lock lock(turns.mutex);
            turns.isOfEngine = false;
            turns.changed.notify_all();
            turns.changed.wait(lock, [] { return turns.isOfEngine; });
        }

        void SetOver() {
            std::lock_guard lock(turns.mutex);
            turns.isOver = true;
            turns.isOfEngine = false;
            turns.changed.notify_all();
        }

        struct FreeSurface {
            void operator()(SDL_Surface *surface) const {
                SDL_DestroySurface(surface);
            }
        };
        using Surface = std::unique_ptr<SDL_Surface, FreeSurface>;

        void Fit(Surface &surface, int width, int height,
                 SDL_PixelFormat format) {
            if(surface && surface->w == width && surface->h == height)
                return;
            surface.reset(SDL_CreateSurface(width, height, format));
            if(!surface)
                throw std::runtime_error(SDL_GetError());
            SDL_SetSurfaceBlendMode(surface.get(), SDL_BLENDMODE_NONE);
        }

        struct Film {
            video::FrameCallback advance;
            Surface picture;
            SDL_Rect bounds{};
            bool isVisible = true;
            bool isPictureVisible = true;
        };

        class Window;
        void PumpFrame();

        struct Session {
            // In the order in which they lie on each other.
            std::vector<std::shared_ptr<Window>> windows;
            Window *modal = nullptr;
            Window *focused = nullptr;
            bool hasStarted = false;
            // Two windows can be seen at once: the one of the game, and one that asks something.
            Surface picture;
            bool isDirty = false;
            std::vector<unsigned> heldKeys;
            std::vector<unsigned> heldPad;
            // How much longer the last pictures took than they are shown.
            std::chrono::steady_clock::duration behind{};
            unsigned frames = 0;

            Window *Main() const;
            Window *Front() const;
        };

        Session &session = *new Session;

        // A finger moves a little while it taps.
        constexpr int kTapSlop = 12;
        constexpr int kDoubleClickSlop = 24;
        // The usual time of Windows.
        constexpr tjs_uint32 kDoubleClickMs = 500;

        class Window final : public iWindowLayer,
                             public std::enable_shared_from_this<Window> {
        public:
            explicit Window(tTJSNI_Window *owner) : native(owner) {}

            bool Live() const { return native != nullptr; }
            bool IsMain() const { return Live() && native->IsMainWindow(); }

            int LayerWidth() const { return layerWidth; }
            int LayerHeight() const { return layerHeight; }
            const SDL_Surface *Drawn() const { return drawn.get(); }

            std::unique_ptr<video::Presentation>
            AddFilm(video::FrameCallback onFrame);

            void PlayFilms(float seconds) {
                const auto playing = films;
                for(const auto &film : playing)
                    if(auto advance = film->advance)
                        advance(seconds);
            }

            // Reads back what was drawn last. Several may have been drawn since.
            void ReadPicture() {
                if(!std::exchange(isPending, false))
                    return;
                if(!snapshot || !snapshot->DownloadFrame())
                    throw std::runtime_error("the picture cannot be read");
                Keep(snapshot->GetPresentationFrame());
            }

            void DrawOn(SDL_Surface *target, SDL_Point at) {
                if(!drawn)
                    return;
                SDL_Rect place{ at.x, at.y, drawn->w, drawn->h };
                SDL_BlitSurface(drawn.get(), nullptr, target, &place);
                for(const auto &film : films) {
                    if(!film->picture || !film->isVisible ||
                       !film->isPictureVisible)
                        continue;
                    SDL_Rect bounds = film->bounds;
                    bounds.x += at.x;
                    bounds.y += at.y;
                    SDL_BlitSurfaceScaled(film->picture.get(), nullptr, target,
                                          &bounds, SDL_SCALEMODE_LINEAR);
                }
            }

            void Point(int x, int y) {
                const bool isInside =
                    x >= 0 && y >= 0 && x < layerWidth && y < layerHeight;
                const bool hasMoved = x != mouseX || y != mouseY;
                mouseX = x;
                mouseY = y;
                if(std::exchange(isPointerInside, isInside) != isInside) {
                    if(isInside)
                        TVPPostInputEvent(
                            new tTVPOnMouseEnterInputEvent(native));
                    else
                        TVPPostInputEvent(
                            new tTVPOnMouseLeaveInputEvent(native));
                }
                if(pressed &&
                   (std::abs(x - pressed->x) > kTapSlop ||
                    std::abs(y - pressed->y) > kTapSlop))
                    pressed.reset();
                if(hasMoved && (isInside || isLeftDown || isRightDown))
                    TVPPostInputEvent(
                        new tTVPOnMouseMoveInputEvent(native, x, y, Shift()),
                        TVP_EPT_DISCARDABLE);
            }

            void PressLeft(bool isDown) {
                if(isDown == isLeftDown || (isDown && !isPointerInside))
                    return;
                isLeftDown = isDown;
                auto &state = krkr::input::sharedState();
                if(isDown) {
                    const auto now = TVPGetRoughTickCount32();
                    isDouble = lastClick &&
                        now - lastClick->at <= kDoubleClickMs &&
                        std::abs(mouseX - lastClick->x) <= kDoubleClickSlop &&
                        std::abs(mouseY - lastClick->y) <= kDoubleClickSlop;
                    state.press(krkr::input::key::leftMouse);
                    pressed = Click{ mouseX, mouseY, now };
                    TVPPostInputEvent(new tTVPOnMouseDownInputEvent(
                        native, mouseX, mouseY, mbLeft,
                        Shift() | (isDouble ? ssDouble : 0)));
                    return;
                }
                state.release(krkr::input::key::leftMouse);
                lastClick.reset();
                if(pressed && isPointerInside) {
                    if(isDouble) {
                        TVPPostInputEvent(new tTVPOnDoubleClickInputEvent(
                            native, mouseX, mouseY));
                    } else {
                        TVPPostInputEvent(
                            new tTVPOnClickInputEvent(native, mouseX, mouseY));
                        lastClick = pressed;
                    }
                }
                pressed.reset();
                TVPPostInputEvent(new tTVPOnMouseUpInputEvent(
                    native, mouseX, mouseY, mbLeft, Shift()));
            }

            void PressRight(bool isDown) {
                if(isDown == isRightDown || (isDown && !isPointerInside))
                    return;
                isRightDown = isDown;
                auto &state = krkr::input::sharedState();
                if(isDown) {
                    state.press(krkr::input::key::rightMouse);
                    TVPPostInputEvent(new tTVPOnMouseDownInputEvent(
                        native, mouseX, mouseY, mbRight, Shift()));
                } else {
                    state.release(krkr::input::key::rightMouse);
                    TVPPostInputEvent(new tTVPOnMouseUpInputEvent(
                        native, mouseX, mouseY, mbRight, Shift()));
                }
            }

            void PressKey(unsigned key, bool isRepeated) {
                InternalKeyDown(static_cast<tjs_uint16>(key),
                                Shift() | (isRepeated ? ssRepeat : 0));
            }

            void ReleaseKey(unsigned key) {
                OnKeyUp(static_cast<tjs_uint16>(key),
                        static_cast<int>(Shift()));
            }

            void TakeFocus() {
                TVPPostInputEvent(new tTVPOnWindowActivateEvent(native, true));
            }

            // Another window takes over, so nothing stays pressed in this one.
            void LoseFocus() {
                if(!Live())
                    return;
                Cancel(isLeftDown, mbLeft, krkr::input::key::leftMouse);
                Cancel(isRightDown, mbRight, krkr::input::key::rightMouse);
                pressed.reset();
                lastClick.reset();
                TVPPostInputEvent(new tTVPOnWindowActivateEvent(native, false));
            }

            void RequestClose() {
                if(!GetFormEnabled() || isClosing)
                    return;
                isClosing = true;
                TVPPostInputEvent(new tTVPOnCloseInputEvent(native));
            }

            // What the engine asks of a window.

            void SetPaintBoxSize(tjs_int w, tjs_int h) override {
                if(w <= 0 || h <= 0)
                    return;
                layerWidth = w;
                layerHeight = h;
            }
            bool GetFormEnabled() override {
                return Live() && isVisible &&
                    (!session.modal || session.modal == this);
            }
            void SetDefaultMouseCursor() override {}
            void GetCursorPos(tjs_int &x, tjs_int &y) override {
                x = mouseX;
                y = mouseY;
            }
            void SetCursorPos(tjs_int, tjs_int) override {}
            void SetHintText(const ttstr &) override {}
            void SetAttentionPoint(tjs_int, tjs_int,
                                   const tTVPFont *) override {}
            void ZoomRectangle(tjs_int &, tjs_int &, tjs_int &,
                               tjs_int &) override {}
            void BringToFront() override {
                auto &windows = session.windows;
                const auto found = std::find(windows.begin(), windows.end(),
                                             shared_from_this());
                if(found == windows.end())
                    return;
                std::rotate(found, found + 1, windows.end());
                session.isDirty = true;
            }
            void ShowWindowAsModal() override {
                if(session.modal == this)
                    TVPThrowExceptionMessage(TJS_W("Window is already modal"));
                const auto lifetime = shared_from_this();
                auto *before = std::exchange(session.modal, this);
                try {
                    SetVisible(true);
                    BringToFront();
                    while(Live() && isVisible && !Application->IsTarminate())
                        PumpFrame();
                } catch(...) {
                    session.modal = before;
                    throw;
                }
                session.modal = before;
                session.isDirty = true;
            }

            bool GetVisible() override { return isVisible; }
            void SetVisible(bool value) override {
                if(std::exchange(isVisible, value) == value)
                    return;
                session.isDirty = true;
                if(value && Live())
                    AskForAll();
            }
            const char *GetCaption() override { return caption.c_str(); }
            void SetCaption(const std::string &value) override {
                caption = value;
            }
            void SetWidth(tjs_int value) override { SetSize(value, height); }
            void SetHeight(tjs_int value) override { SetSize(width, value); }
            void SetSize(tjs_int w, tjs_int h) override {
                if(w > 0)
                    width = w;
                if(h > 0)
                    height = h;
            }
            void GetSize(tjs_int &w, tjs_int &h) override {
                w = width;
                h = height;
            }
            tjs_int GetWidth() const override { return width; }
            tjs_int GetHeight() const override { return height; }
            void GetWinSize(tjs_int &w, tjs_int &h) override {
                GetSize(w, h);
            }
            void SetZoom(tjs_int numer, tjs_int denom) override {
                if(numer <= 0 || denom <= 0)
                    TVPThrowExceptionMessage(
                        TJS_W("Window zoom must be positive"));
                ZoomNumer = numer;
                ZoomDenom = denom;
            }
            // The picture always fills what the front end gives it, but a game reads its own setting back.
            void SetFullScreenMode(bool value) override {
                isFullScreen = value;
            }
            bool GetFullScreenMode() const override { return isFullScreen; }

            void UpdateDrawBuffer(iTVPTexture2D *source) override {
                if(!source)
                    return;
                session.isDirty = true;
                auto *texture =
                    dynamic_cast<krkr::sdl::gpu::HybridTexture *>(source);
                isPending = texture && texture->SnapshotFrame(snapshot);
                if(!isPending)
                    Keep(source->GetSoftwarePresentationFrame());
            }

            void InvalidateClose() override {
                native = nullptr;
                snapshot.reset();
                isPending = false;
                session.isDirty = true;
            }
            bool GetWindowActive() override {
                return GetFormEnabled() && session.focused == this;
            }
            void Close() override {
                if(!Live() || isClosing)
                    return;
                const auto lifetime = shared_from_this();
                auto *owner = native->GetOwnerNoAddRef();
                tTJSVariant canClose(true);
                static ttstr eventName(TJS_W("onCloseQuery"));
                isClosing = isClosedByGame = true;
                try {
                    TVPPostEvent(owner, owner, eventName, 0, TVP_EPT_IMMEDIATE,
                                 1, &canClose);
                } catch(...) {
                    isClosing = isClosedByGame = false;
                    throw;
                }
                isClosing = isClosedByGame = false;
            }
            void OnCloseQueryCalled(bool isAllowed) override {
                if(!std::exchange(isClosing, false) || !isAllowed || !native)
                    return;
                if(session.modal == this || (!isClosedByGame && !IsMain())) {
                    SetVisible(false);
                    return;
                }
                auto *owner = native->GetOwnerNoAddRef();
                owner->Invalidate(0, nullptr, nullptr, owner);
            }

            void InternalKeyDown(tjs_uint16 key, tjs_uint32 shift) override {
                TVPPostInputEvent(
                    new tTVPOnKeyDownInputEvent(native, key, shift));
            }
            void OnKeyUp(tjs_uint16 key, int shift) override {
                TVPPostInputEvent(
                    new tTVPOnKeyUpInputEvent(native, key, shift));
            }
            void OnKeyPress(tjs_uint16 key, int, bool, bool) override {
                TVPPostInputEvent(new tTVPOnKeyPressInputEvent(native, key));
            }

            tTVPImeMode GetDefaultImeMode() const override { return imDisable; }
            void SetDefaultImeMode(tTVPImeMode, bool) override {}
            void SetImeMode(tTVPImeMode) override {}
            void ResetImeMode() override {}
            void UpdateWindow(tTVPUpdateType) override {
                if(!native)
                    return;
                AskForAll();
                TVPDeliverWindowUpdateEvents();
            }
            void SetVisibleFromScript(bool value) override {
                SetVisible(value);
            }
            void SetUseMouseKey(bool value) override { usesMouseKey = value; }
            bool GetUseMouseKey() const override { return usesMouseKey; }
            void ResetMouseVelocity() override {}
            void ResetTouchVelocity(tjs_int) override {}
            bool GetMouseVelocity(float &x, float &y,
                                  float &speed) const override {
                x = y = speed = 0;
                return false;
            }
            void TickBeat() override {}

        private:
            struct Click {
                int x, y;
                tjs_uint32 at;
            };
            class FilmOfWindow;

            static tjs_uint32 Shift() {
                return krkr::input::legacyShiftFlags(
                    krkr::input::sharedState());
            }

            void Cancel(bool &isDown, tTVPMouseButton button, unsigned key) {
                if(!std::exchange(isDown, false))
                    return;
                krkr::input::sharedState().release(key);
                TVPPostInputEvent(new tTVPOnMouseUpInputEvent(
                    native, mouseX, mouseY, button, Shift(), true));
            }

            void AskForAll() {
                native->NotifyWindowExposureToLayer(
                    tTVPRect(0, 0, layerWidth, layerHeight));
                native->RequestUpdate();
            }

            void Keep(const render::TextureFrame &frame) {
                const auto *rgba = std::get_if<render::RGBAFrame>(&frame);
                if(!rgba)
                    throw std::runtime_error("the picture is not in memory");
                if(!rgba->width || !rgba->height)
                    return;
                Fit(drawn, static_cast<int>(rgba->width),
                    static_cast<int>(rgba->height), SDL_PIXELFORMAT_RGBA32);
                auto *row = static_cast<std::uint8_t *>(drawn->pixels);
                for(unsigned y = 0; y < rgba->height; ++y, row += drawn->pitch)
                    std::memcpy(row, rgba->Row(y),
                                std::size_t(rgba->width) * 4);
            }

            tTJSNI_Window *native;
            std::vector<std::shared_ptr<Film>> films;
            std::unique_ptr<krkr::sdl::gpu::Texture> snapshot;
            // Whether `snapshot` is newer than `drawn`.
            bool isPending = false;
            Surface drawn;
            std::string caption = "krkr2";
            int width = 640, height = 480;
            int layerWidth = 640, layerHeight = 480;
            int mouseX = -1, mouseY = -1;
            std::optional<Click> pressed;
            std::optional<Click> lastClick;
            bool isDouble = false;
            bool isLeftDown = false, isRightDown = false;
            bool isPointerInside = false;
            bool isVisible = false, isFullScreen = false;
            bool usesMouseKey = false;
            bool isClosing = false, isClosedByGame = false;
        };

        class Window::FilmOfWindow final : public video::Presentation {
            std::weak_ptr<Window> owner;
            std::shared_ptr<Film> film;
            std::vector<std::uint8_t> planes;

        public:
            FilmOfWindow(Window &window, video::FrameCallback onFrame) :
                owner(window.weak_from_this()),
                film(std::make_shared<Film>()) {
                film->advance = std::move(onFrame);
                window.films.push_back(film);
            }
            ~FilmOfWindow() override {
                film->advance = {};
                if(const auto window = owner.lock()) {
                    auto &films = window->films;
                    films.erase(std::remove(films.begin(), films.end(), film),
                                films.end());
                }
                session.isDirty = true;
            }
            void SetVisible(bool value) override {
                if(std::exchange(film->isVisible, value) != value)
                    session.isDirty = true;
            }
            void SetPictureVisible(bool value) override {
                if(std::exchange(film->isPictureVisible, value) != value)
                    session.isDirty = true;
            }
            void Present(const video::Yuv420Frame &frame,
                         const video::Bounds &bounds) override {
                const int w = frame.width, h = frame.height;
                if(w <= 0 || h <= 0 || !frame.y || !frame.u || !frame.v)
                    return;
                // SDL wants the three planes one after the other.
                const std::size_t luma = std::size_t(w) * h;
                const std::size_t chroma =
                    std::size_t((w + 1) / 2) * ((h + 1) / 2);
                planes.resize(luma + 2 * chroma);
                std::memcpy(planes.data(), frame.y, luma);
                std::memcpy(planes.data() + luma, frame.u, chroma);
                std::memcpy(planes.data() + luma + chroma, frame.v, chroma);
                Fit(film->picture, w, h, SDL_PIXELFORMAT_XRGB8888);
                if(!SDL_ConvertPixelsAndColorspace(
                       w, h, SDL_PIXELFORMAT_IYUV, SDL_COLORSPACE_BT601_LIMITED,
                       0, planes.data(), w, SDL_PIXELFORMAT_XRGB8888,
                       SDL_COLORSPACE_SRGB, 0, film->picture->pixels,
                       film->picture->pitch))
                    TVPLog(TVPLogLevel::Warn, "movie", SDL_GetError());
                film->bounds = { bounds.left, bounds.top, bounds.width,
                                 bounds.height };
                session.isDirty = true;
            }
        };

        std::unique_ptr<video::Presentation>
        Window::AddFilm(video::FrameCallback onFrame) {
            return std::make_unique<FilmOfWindow>(*this, std::move(onFrame));
        }

        Window *Session::Main() const {
            for(const auto &window : windows)
                if(window->IsMain())
                    return window.get();
            return nullptr;
        }

        Window *Session::Front() const {
            if(modal)
                return modal;
            for(auto window = windows.rbegin(); window != windows.rend();
                ++window)
                if((*window)->Live() && (*window)->GetVisible())
                    return window->get();
            return nullptr;
        }

        // The window in front, and the one that the picture is as large as.
        struct Stack {
            Window *front;
            Window *ground;
            // Where `front` lies on `ground`.
            SDL_Point at;
        };

        std::optional<Stack> StackOfWindows() {
            auto *front = session.Front();
            if(!front)
                return std::nullopt;
            auto *main = session.Main();
            // One that is larger than the window of the game is shown alone.
            const bool isOnMain = main && main != front && main->GetVisible() &&
                front->LayerWidth() <= main->LayerWidth() &&
                front->LayerHeight() <= main->LayerHeight();
            if(!isOnMain)
                return Stack{ front, front, { 0, 0 } };
            return Stack{ front,
                          main,
                          { (main->LayerWidth() - front->LayerWidth()) / 2,
                            (main->LayerHeight() - front->LayerHeight()) /
                                2 } };
        }

        void Focus(Window *front) {
            if(session.focused == front)
                return;
            const auto &all = session.windows;
            const bool isThere =
                std::any_of(all.begin(), all.end(), [](const auto &window) {
                    return window.get() == session.focused;
                });
            if(isThere)
                session.focused->LoseFocus();
            session.focused = front;
            if(front)
                front->TakeFocus();
        }

        void PressKeys(Window &front) {
            auto &state = krkr::input::sharedState();
            auto &held = session.heldKeys;
            for(const auto &key : std::exchange(input.keys, {})) {
                const auto found =
                    std::find(held.begin(), held.end(), key.code);
                const bool isHeld = found != held.end();
                if(key.code && key.isDown) {
                    if(!isHeld) {
                        held.push_back(key.code);
                        state.press(key.code);
                    }
                    front.PressKey(key.code, isHeld);
                } else if(isHeld) {
                    held.erase(found);
                    state.release(key.code);
                    front.ReleaseKey(key.code);
                }
                if(key.isDown && key.text)
                    front.OnKeyPress(key.text, 0, false, false);
            }
        }

        void PressPad(Window &front) {
            const auto has = [](const std::vector<unsigned> &keys,
                                unsigned key) {
                return std::find(keys.begin(), keys.end(), key) != keys.end();
            };
            auto &state = krkr::input::sharedState();
            const auto before = std::exchange(session.heldPad, input.pad);
            for(const auto key : input.pad)
                if(!has(before, key)) {
                    state.press(key);
                    state.press(VK_PADANY);
                    front.PressKey(key, false);
                }
            for(const auto key : before)
                if(!has(input.pad, key)) {
                    state.release(key);
                    front.ReleaseKey(key);
                }
            if(!before.empty() && input.pad.empty())
                state.release(VK_PADANY);
        }

        void TakeInput() {
            const auto stack = StackOfWindows();
            Focus(stack ? stack->front : nullptr);
            // Without a window the keys wait for the next one.
            if(!stack)
                return;
            auto &front = *stack->front;
            const auto &ground = *stack->ground;
            front.Point(
                static_cast<int>(input.x * ground.LayerWidth()) - stack->at.x,
                static_cast<int>(input.y * ground.LayerHeight()) -
                    stack->at.y);
            front.PressLeft(input.isLeftDown);
            front.PressRight(input.isRightDown);
            PressKeys(front);
            PressPad(front);
        }

        void Draw() {
            const auto stack = StackOfWindows();
            if(!session.isDirty || !stack)
                return;
            auto &ground = *stack->ground;
            ground.ReadPicture();
            stack->front->ReadPicture();
            if(!ground.Drawn())
                return;
            session.isDirty = false;
            Fit(session.picture, ground.Drawn()->w, ground.Drawn()->h,
                SDL_PIXELFORMAT_XRGB8888);
            auto *picture = session.picture.get();
            ground.DrawOn(picture, { 0, 0 });
            if(stack->front != stack->ground)
                stack->front->DrawOn(picture, stack->at);
            // SDL leaves room at the end of rows only where a pixel is smaller.
            if(picture->pitch != picture->w * 4)
                throw std::logic_error("the rows of the picture have gaps");
            output.pixels = static_cast<const std::uint32_t *>(picture->pixels);
            output.width = static_cast<unsigned>(picture->w);
            output.height = static_cast<unsigned>(picture->h);
            output.isNew = true;
        }

        // Whole milliseconds, of which some steps have one more, so that a second has 1000.
        std::uint32_t NextStep() {
            const auto before = session.frames++ % kFramesPerSecond;
            return (before + 1) * 1000 / kFramesPerSecond -
                before * 1000 / kFramesPerSecond;
        }

        // Why some pictures are left out: the front end asks for each in turn, so on a slow device the game and its
        // sound would slow down with the pictures. With this limit some are drawn on the slowest device too.
        constexpr std::chrono::milliseconds kMostBehind{ 100 };

        void PumpFrame() {
            PassToFront();
            const auto began = std::chrono::steady_clock::now();
            TakeInput();
            auto *main = session.Main();
            if(std::exchange(wantsClose, false) && main)
                main->RequestClose();

            const auto step = NextStep();
            krkr::virtualclock::Advance(step);
            TVPAdvanceVirtualTimers();
            TVPAdvanceNullAudio(step);
            TVPUpdateEngineFrame();
            const auto windows = session.windows;
            for(const auto &window : windows)
                window->PlayFilms(static_cast<float>(step) / 1000);

            if(session.behind.count() == 0)
                Draw();
            auto &all = session.windows;
            all.erase(std::remove_if(
                          all.begin(), all.end(),
                          [](const auto &window) { return !window->Live(); }),
                      all.end());

            using Duration = std::chrono::steady_clock::duration;
            constexpr Duration shown =
                std::chrono::duration_cast<Duration>(std::chrono::seconds(1)) /
                kFramesPerSecond;
            const Duration took = std::chrono::steady_clock::now() - began;
            session.behind =
                std::clamp<Duration>(session.behind + took - shown,
                                     Duration::zero(), kMostBehind);
        }

        void OpenGraphics() {
            SDL_SetMainReady();
            // Why: SDL makes windows of Android only within its own activity.
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
            SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, "libvulkan.so");
            krkr::render::RequireGpuBackend();
            if(!krkr::sdl::gpu::AcquireSharedDevice())
                throw std::runtime_error(
                    "the graphics chip cannot be used: " +
                    std::string(krkr::sdl::gpu::SharedDeviceLastError()));
        }

        void Play(const std::string &game) {
            std::vector<std::string> told{ "krkr2",     "--game",
                                           game,        "--log-dir",
                                           systemFolder };
            std::vector<char *> arguments;
            for(auto &text : told)
                arguments.push_back(text.data());
            const int count = static_cast<int>(arguments.size());
            arguments.push_back(nullptr);

            TVPInitLogging({ TVPLogInitLevel::Warn, nullptr, nullptr });
            TVPRedirectLogsToStderr();
            krkr::host::LocalServices services(systemFolder);
            if(krkr::launch::PrepareDesktopLaunch(count, arguments.data()) >= 0)
                throw std::runtime_error("the game cannot be opened: " +
                                         krkr::launch::DesktopLaunchError());
            TVPSetModalDialogsSuppressed(true);
            OpenGraphics();
            TVPMainThreadID = std::this_thread::get_id();
            krkr::i18n::SetLanguage(TVPGetCurrentLanguage());
            krkr::virtualclock::Enable(0);
            TVPUseNullAudioRenderer();
            Application->StartApplication(ttstr(krkr::launch::DesktopTarget()));
            if(session.hasStarted) {
                TVPOnHostForeground();
                while(!session.windows.empty())
                    PumpFrame();
            } else if(!Application->IsTarminate()) {
                std::fprintf(stderr, "krkr2: the game has opened no window\n");
            }
            if(Application->IsTarminate())
                TVPUpdateEngineFrame();
            TVPSystemUninit();
            krkr::sdl::gpu::ResetSharedDevice();
        }
    } // namespace

    bool Start(const std::string &game, const std::string &system) {
        systemFolder = system;
        turns.isOfEngine = true;
        std::thread([game] {
            try {
                Play(game);
            } catch(const std::exception &error) {
                std::fprintf(stderr, "krkr2: %s\n", error.what());
            } catch(...) {
                std::fprintf(stderr, "krkr2: the engine has failed\n");
            }
            SetOver();
        }).detach();
        std::unique_lock lock(turns.mutex);
        turns.changed.wait(lock, [] { return !turns.isOfEngine; });
        return !turns.isOver;
    }

    bool GoOn(Input given, Output &made) {
        input = std::move(given);
        output.sound.clear();
        output.isNew = false;
        PassToEngine();
        made = output;
        std::lock_guard lock(turns.mutex);
        return !turns.isOver;
    }

    void Close() {
        wantsClose = true;
        // Why an end: a game can ask whether it should really end, and here nobody answers. It has written what it
        // keeps before that.
        constexpr unsigned kMostFrames = 2 * kFramesPerSecond;
        Output unseen;
        for(unsigned i = 0; i < kMostFrames && GoOn({}, unseen); ++i) {
        }
    }

    void TakeSound(const void *samples, std::size_t bytes) {
        const auto *values = static_cast<const std::int16_t *>(samples);
        output.sound.insert(output.sound.end(), values,
                            values + bytes / sizeof(std::int16_t));
    }

    void End() {
        SetOver();
        // Why: the engine asks for it in the middle of a script and expects no return.
        for(;;)
            std::this_thread::sleep_for(std::chrono::hours(1));
    }

    std::string SystemFolder() { return systemFolder; }
} // namespace krkr::core

iWindowLayer *TVPCreateAndAddWindow(tTJSNI_Window *owner) {
    auto window = std::make_shared<krkr::core::Window>(owner);
    krkr::core::session.windows.push_back(window);
    krkr::core::session.hasStarted = true;
    return window.get();
}

bool TVPGetScreenSize(tjs_int index, tjs_int &width, tjs_int &height) {
    // A usual screen: the front end shows the picture in any size.
    width = 1920;
    height = 1080;
    return index == 0;
}

namespace TJS {
    void TVPConsoleLog(const ttstr &line) { G_Tjs2Log.info(line.AsU8String()); }
} // namespace TJS

namespace krkr::video {
    std::unique_ptr<Presentation>
    CreateWindowPresentation(iWindowLayer &window, FrameCallback callback) {
        return static_cast<krkr::core::Window &>(window).AddFilm(
            std::move(callback));
    }
} // namespace krkr::video

int TVPDrawSceneOnce(int) { return 0; }

void TVPCaptureHostFrame(const std::string &,
                         std::function<void(bool)> completion) {
    completion(false);
}

bool TVPCopyFile(const std::string &from, const std::string &to) {
    const auto source = std::filesystem::u8path(from);
    const auto target = std::filesystem::u8path(to);
    std::error_code error;
    // A folder copied into itself would never end.
    const auto inside = std::filesystem::weakly_canonical(target, error)
                            .lexically_relative(std::filesystem::weakly_canonical(
                                source, error));
    if(error || (!inside.empty() && *inside.begin() != ".."))
        return false;
    std::filesystem::copy(source, target,
                          std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::overwrite_existing,
                          error);
    return !error;
}

void TVPOpenPatchLibUrl() {}

// Nothing here can ask the player. What is asked is written down, and the answer is the last one, which is "No" where
// there are two.
namespace krkr::sdl {
    void PumpNativeDialogs() {}
    void CloseNativeDialogs() {}
    void ShowPopupMenu(tTJSNI_MenuItem *) {}

    std::string ShowFileSelector(const std::string &, const std::string &,
                                 const std::string &, bool) {
        return {};
    }

    int ShowMessage(const std::string &text, const std::string &caption,
                    const std::vector<std::string> &buttons) {
        std::fprintf(stderr, "%s: %s\n", caption.c_str(), text.c_str());
        return buttons.empty() ? 0 : static_cast<int>(buttons.size()) - 1;
    }

    int ShowInputBox(std::string &, const std::string &caption,
                     const std::string &prompt,
                     const std::vector<std::string> &) {
        std::fprintf(stderr, "%s: %s\n", caption.c_str(), prompt.c_str());
        return -1;
    }
} // namespace krkr::sdl

void TVPShowPopMenu(tTJSNI_MenuItem *) {}

std::string TVPShowFileSelector(const std::string &, const std::string &,
                                std::string, bool) {
    return {};
}
