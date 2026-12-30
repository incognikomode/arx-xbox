// Arx Libertatis on the Xbox: the app itself, and the part of SDL 2 the game uses, on an app window and the Xbox controller.
// Licensed under the GNU General Public License version 3 or later, like Arx Libertatis.
#define NOMINMAX
#define SDL_MAIN_HANDLED
#define _CRT_SECURE_NO_WARNINGS
#include <unknwn.h>
#include <windows.h>
#include <fileapifromapp.h>
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Search.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.ViewManagement.h>
#undef min
#undef max
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <SDL.h>
#include <SDL_syswm.h>

namespace fs = std::filesystem;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::Gaming::Input;
using namespace winrt::Windows::UI::Core;

int utf8_main(int argc, char * argv[]);

namespace {

winrt::agile_ref<CoreWindow> g_window{ nullptr };
bool g_visible = true;
int g_width = 1920, g_height = 1080;
std::deque<SDL_Event> g_events;
GamepadReading g_pad = { };
bool g_padPresent = false;
LARGE_INTEGER g_start, g_frequency;

void push(Uint8 windowEvent) {
	SDL_Event event = { };
	event.type = SDL_WINDOWEVENT;
	event.window.windowID = 1;
	event.window.event = windowEvent;
	event.window.data1 = g_width, event.window.data2 = g_height;
	g_events.push_back(event);
}

void pump() {
	if(auto window = g_window.get()) {
		// While another app is in front there is nothing to do: wait for the next message
		window.Dispatcher().ProcessEvents(g_visible ? CoreProcessEventsOption::ProcessAllIfPresent
		                                            : CoreProcessEventsOption::ProcessOneAndAllPending);
	}
	g_padPresent = false;
	for(auto const & pad : Gamepad::Gamepads()) {
		g_pad = pad.GetCurrentReading();
		g_padPresent = true;
		break;
	}
}

int displayMode(SDL_DisplayMode * mode) {
	*mode = { SDL_PIXELFORMAT_RGBA32, g_width, g_height, 60, nullptr };
	return 0;
}

LONG CALLBACK onCrash(EXCEPTION_POINTERS * info) {
	DWORD code = info->ExceptionRecord->ExceptionCode;
	if(code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_ILLEGAL_INSTRUCTION
	   && code != 0xC0000409) {
		return EXCEPTION_CONTINUE_SEARCH;
	}
	DWORD64 base = DWORD64(GetModuleHandleW(nullptr));
	std::printf("CRASH %08lx at app+%llx, address %llx\n", code, info->ContextRecord->Rip - base,
	            info->ExceptionRecord->NumberParameters > 1 ? info->ExceptionRecord->ExceptionInformation[1] : 0);
	if(code != EXCEPTION_STACK_OVERFLOW) {
		CONTEXT context = *info->ContextRecord;
		for(int i = 0; i < 24 && context.Rip; i++) {
			DWORD64 image = 0;
			auto function = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
			std::printf("  %s+%llx\n", image == base ? "app" : "system", context.Rip - (image ? image : base));
			if(!function) {
				break;
			}
			void * data = nullptr;
			DWORD64 frame = 0;
			RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context, &data, &frame, nullptr);
		}
	}
	std::fflush(stdout);
	return EXCEPTION_CONTINUE_SEARCH;
}

struct App : winrt::implements<App, IFrameworkViewSource, IFrameworkView> {
	
	IFrameworkView CreateView() { return *this; }
	void Load(winrt::hstring const &) { }
	void Uninitialize() { }
	
	void Initialize(CoreApplicationView const & view) {
		view.Activated([](auto &&, auto &&) { CoreWindow::GetForCurrentThread().Activate(); });
	}
	
	void SetWindow(CoreWindow const & window) {
		g_window = window;
		using namespace winrt::Windows::UI::ViewManagement;
		ApplicationView::GetForCurrentView().SetDesiredBoundsMode(ApplicationViewBoundsMode::UseCoreWindow);
		window.VisibilityChanged([](auto &&, VisibilityChangedEventArgs const & args) {
			g_visible = args.Visible();
			push(g_visible ? SDL_WINDOWEVENT_FOCUS_GAINED : SDL_WINDOWEVENT_FOCUS_LOST);
		});
		// B would otherwise leave the app
		winrt::Windows::UI::Core::SystemNavigationManager::GetForCurrentView().BackRequested([](auto &&, BackRequestedEventArgs const & args) {
			args.Handled(true);
		});
	}
	
	void Run() {
		
		auto window = g_window.get();
		window.Activate();
		window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
		window.PointerCursor(nullptr);
		
		fs::path local(std::wstring_view(winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path()));
		fs::path package(std::wstring_view(winrt::Windows::ApplicationModel::Package::Current().InstalledLocation().Path()));
		(void)_wfreopen((local / "log.txt").c_str(), L"w", stdout);
		(void)_wfreopen((local / "errors.txt").c_str(), L"w", stderr);
		AddVectoredExceptionHandler(1, onCrash);
		
		_putenv_s("ARX_GAMEPAD_ONLY", "1");
		// For tests: one NAME=value on each line
		std::ifstream env(local / "env.txt");
		for(std::string line; std::getline(env, line); ) {
			while(!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			if(size_t equals = line.find('='); equals != std::string::npos && line[0] != '#') {
				_putenv_s(line.substr(0, equals).c_str(), line.substr(equals + 1).c_str());
			}
		}
		
		// The game's files: in the app's own folder, or on a USB drive in a folder called ArxFatalis
		std::error_code error;
		fs::path game;
		std::vector<fs::path> places = { local / "game" };
		std::thread([&places]() {
			// Not on the window's own thread, which may not wait
			winrt::init_apartment();
			try {
				for(auto const & drive : winrt::Windows::Storage::KnownFolders::RemovableDevices().GetFoldersAsync().get()) {
					if(!drive.Path().empty()) {
						places.push_back(fs::path(std::wstring_view(drive.Path())) / "ArxFatalis");
					}
				}
			} catch(winrt::hresult_error const & e) {
				std::printf("USB drives: %ls\n", e.message().c_str());
			}
		}).join();
		for(const fs::path & place : places) {
			WIN32_FILE_ATTRIBUTE_DATA data;
			if(GetFileAttributesExFromAppW((place / "data.pak").c_str(), GetFileExInfoStandard, &data)) {
				game = place;
				break;
			}
		}
		std::printf("game files: %s\n", game.empty() ? "not found" : game.string().c_str());
		
		fs::path config = local / "config";
		fs::create_directories(config, error);
		fs::create_directories(local / "user", error);
		fs::create_directories(local / "game" / "misc", error);
		fs::create_directories(local / "game" / "graph", error);
		ULARGE_INTEGER space = { };
		GetDiskFreeSpaceExW(local.c_str(), &space, nullptr, nullptr);
		std::printf("free space: %llu MB\n", space.QuadPart >> 20);
		std::fflush(stdout);
		if(!fs::exists(config / "cfg.ini", error)) {
			fs::copy_file(package / "cfg_xbox.ini", config / "cfg.ini", error);
		}
		
		std::vector<std::string> args = { "arx", "-n", "-d", (package / "data").string() };
		args.insert(args.end(), { "-d", (local / "game").string() });
		if(fs::exists(package / "game", error)) { // The few loose files of the game, if packed for one's own console
			args.insert(args.end(), { "-d", (package / "game").string() });
		}
		if(!game.empty() && game != local / "game") {
			args.insert(args.end(), { "-d", game.string() });
		}
		args.insert(args.end(), { "-u", (local / "user").string(), "-c", config.string() });
		std::ifstream extra(local / "args.txt");
		for(std::string arg; extra >> arg; ) {
			args.push_back(arg);
		}
		std::vector<char *> argv;
		for(std::string & arg : args) {
			argv.push_back(arg.data());
		}
		argv.push_back(nullptr);
		
		int result = utf8_main(int(args.size()), argv.data());
		std::printf("ended with %d\n", result);
		std::fflush(stdout);
		CoreApplication::Exit();
	}
	
};

} // anonymous namespace

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
	winrt::init_apartment();
	QueryPerformanceFrequency(&g_frequency);
	QueryPerformanceCounter(&g_start);
	CoreApplication::Run(winrt::make<App>());
	return 0;
}

extern "C" {

// Basics
int SDLCALL SDL_Init(Uint32) { return 0; }
int SDLCALL SDL_InitSubSystem(Uint32) { return 0; }
void SDLCALL SDL_QuitSubSystem(Uint32) { }
void SDLCALL SDL_Quit() { }
Uint32 SDLCALL SDL_WasInit(Uint32 flags) { return flags; }
void SDLCALL SDL_GetVersion(SDL_version * version) { SDL_VERSION(version); }
const char * SDLCALL SDL_GetError() { return ""; }
void SDLCALL SDL_ClearError() { }
void SDLCALL SDL_free(void * memory) { std::free(memory); }
SDL_bool SDLCALL SDL_SetHint(const char *, const char *) { return SDL_TRUE; }
const char * SDLCALL SDL_GetHint(const char *) { return nullptr; }
Uint32 SDLCALL SDL_GetTicks() {
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return Uint32((now.QuadPart - g_start.QuadPart) * 1000 / g_frequency.QuadPart);
}
int SDLCALL SDL_ShowMessageBox(const SDL_MessageBoxData * data, int * button) {
	std::printf("MESSAGE %s: %s\n", data->title, data->message);
	std::fflush(stdout);
	*button = data->numbuttons ? data->buttons[0].buttonid : 0;
	return 0;
}
int SDLCALL SDL_ShowSimpleMessageBox(Uint32, const char * title, const char * message, SDL_Window *) {
	std::printf("MESSAGE %s: %s\n", title, message);
	std::fflush(stdout);
	return 0;
}

// Events
Uint8 SDLCALL SDL_EventState(Uint32, int) { return SDL_ENABLE; }
void SDLCALL SDL_SetEventFilter(SDL_EventFilter, void *) { }
int SDLCALL SDL_PollEvent(SDL_Event * event) {
	static bool s_pumped = false;
	if(g_events.empty() && !s_pumped) {
		pump();
		s_pumped = true;
	}
	if(g_events.empty()) {
		s_pumped = false;
		return 0;
	}
	*event = g_events.front();
	g_events.pop_front();
	return 1;
}
int SDLCALL SDL_WaitEvent(SDL_Event * event) {
	while(!SDL_PollEvent(event)) {
		Sleep(10);
	}
	return 1;
}

// Window
static SDL_Window * window() { return reinterpret_cast<SDL_Window *>(size_t(1)); }
SDL_Window * SDLCALL SDL_CreateWindow(const char *, int, int, int, int, Uint32) {
	push(SDL_WINDOWEVENT_FOCUS_GAINED);
	return window();
}
void SDLCALL SDL_DestroyWindow(SDL_Window *) { }
void SDLCALL SDL_ShowWindow(SDL_Window *) { }
void SDLCALL SDL_HideWindow(SDL_Window *) { }
void SDLCALL SDL_RestoreWindow(SDL_Window *) { }
void SDLCALL SDL_MinimizeWindow(SDL_Window *) { }
void SDLCALL SDL_SetWindowTitle(SDL_Window *, const char *) { }
void SDLCALL SDL_SetWindowSize(SDL_Window *, int, int) { }
void SDLCALL SDL_GetWindowSize(SDL_Window *, int * width, int * height) { *width = g_width, *height = g_height; }
int SDLCALL SDL_SetWindowFullscreen(SDL_Window *, Uint32) { return 0; }
int SDLCALL SDL_SetWindowDisplayMode(SDL_Window *, const SDL_DisplayMode *) { return 0; }
int SDLCALL SDL_SetWindowBrightness(SDL_Window *, float) { return -1; }
int SDLCALL SDL_GetWindowGammaRamp(SDL_Window *, Uint16 *, Uint16 *, Uint16 *) { return -1; }
int SDLCALL SDL_SetWindowGammaRamp(SDL_Window *, const Uint16 *, const Uint16 *, const Uint16 *) { return -1; }
Uint32 SDLCALL SDL_GetWindowFlags(SDL_Window *) {
	return SDL_WINDOW_SHOWN | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS;
}
int SDLCALL SDL_GetWindowDisplayIndex(SDL_Window *) { return 0; }
int SDLCALL SDL_GetNumVideoDisplays() { return 1; }
int SDLCALL SDL_GetNumDisplayModes(int) { return 1; }
int SDLCALL SDL_GetDisplayMode(int, int, SDL_DisplayMode * mode) { return displayMode(mode); }
int SDLCALL SDL_GetCurrentDisplayMode(int, SDL_DisplayMode * mode) { return displayMode(mode); }
int SDLCALL SDL_GetDesktopDisplayMode(int, SDL_DisplayMode * mode) { return displayMode(mode); }
SDL_DisplayMode * SDLCALL SDL_GetClosestDisplayMode(int, const SDL_DisplayMode *, SDL_DisplayMode * mode) {
	displayMode(mode);
	return mode;
}
SDL_bool SDLCALL SDL_GetWindowWMInfo(SDL_Window *, SDL_SysWMinfo * info) {
	info->subsystem = SDL_SYSWM_WINRT;
	// Same place as info.winrt.window, which only exists when the SDL headers are set up for apps
	*reinterpret_cast<void **>(&info->info) = winrt::get_abi(g_window.get());
	return SDL_TRUE;
}
void SDLCALL SDL_EnableScreenSaver() { }
void SDLCALL SDL_DisableScreenSaver() { }

// Mouse, keyboard and text: there is only the controller
int SDLCALL SDL_ShowCursor(int) { return 0; }
int SDLCALL SDL_SetRelativeMouseMode(SDL_bool) { return 0; }
void SDLCALL SDL_WarpMouseInWindow(SDL_Window *, int, int) { }
void SDLCALL SDL_StartTextInput() { }
void SDLCALL SDL_StopTextInput() { }
void SDLCALL SDL_SetTextInputRect(const SDL_Rect *) { }
char * SDLCALL SDL_GetClipboardText() { return _strdup(""); }
int SDLCALL SDL_SetClipboardText(const char *) { return 0; }
const char * SDLCALL SDL_GetKeyName(SDL_Keycode) { return ""; }
const char * SDLCALL SDL_GetScancodeName(SDL_Scancode) { return ""; }
SDL_Keycode SDLCALL SDL_GetKeyFromScancode(SDL_Scancode) { return SDLK_UNKNOWN; }

// OpenGL: not on this machine
SDL_GLContext SDLCALL SDL_GL_CreateContext(SDL_Window *) { return nullptr; }
void SDLCALL SDL_GL_DeleteContext(SDL_GLContext) { }
int SDLCALL SDL_GL_GetAttribute(SDL_GLattr, int * value) { *value = 0; return 0; }
int SDLCALL SDL_GL_SetAttribute(SDL_GLattr, int) { return 0; }
int SDLCALL SDL_GL_SetSwapInterval(int) { return 0; }
void SDLCALL SDL_GL_SwapWindow(SDL_Window *) { }
void * SDLCALL SDL_GL_GetProcAddress(const char *) { return nullptr; }

// Controller
static SDL_GameController * controller() { return reinterpret_cast<SDL_GameController *>(size_t(1)); }
int SDLCALL SDL_NumJoysticks() { return g_padPresent ? 1 : 0; }
SDL_bool SDLCALL SDL_IsGameController(int) { return SDL_TRUE; }
SDL_GameController * SDLCALL SDL_GameControllerOpen(int) { return controller(); }
void SDLCALL SDL_GameControllerClose(SDL_GameController *) { }
SDL_bool SDLCALL SDL_GameControllerGetAttached(SDL_GameController *) { return g_padPresent ? SDL_TRUE : SDL_FALSE; }
const char * SDLCALL SDL_GameControllerName(SDL_GameController *) { return "Xbox controller"; }
Uint8 SDLCALL SDL_GameControllerGetButton(SDL_GameController *, SDL_GameControllerButton button) {
	GamepadButtons mask = GamepadButtons::None;
	switch(button) {
		case SDL_CONTROLLER_BUTTON_A: mask = GamepadButtons::A; break;
		case SDL_CONTROLLER_BUTTON_B: mask = GamepadButtons::B; break;
		case SDL_CONTROLLER_BUTTON_X: mask = GamepadButtons::X; break;
		case SDL_CONTROLLER_BUTTON_Y: mask = GamepadButtons::Y; break;
		case SDL_CONTROLLER_BUTTON_BACK: mask = GamepadButtons::View; break;
		case SDL_CONTROLLER_BUTTON_START: mask = GamepadButtons::Menu; break;
		case SDL_CONTROLLER_BUTTON_LEFTSTICK: mask = GamepadButtons::LeftThumbstick; break;
		case SDL_CONTROLLER_BUTTON_RIGHTSTICK: mask = GamepadButtons::RightThumbstick; break;
		case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: mask = GamepadButtons::LeftShoulder; break;
		case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: mask = GamepadButtons::RightShoulder; break;
		case SDL_CONTROLLER_BUTTON_DPAD_UP: mask = GamepadButtons::DPadUp; break;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN: mask = GamepadButtons::DPadDown; break;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT: mask = GamepadButtons::DPadLeft; break;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: mask = GamepadButtons::DPadRight; break;
		default: break;
	}
	return (g_pad.Buttons & mask) != GamepadButtons::None;
}
Sint16 SDLCALL SDL_GameControllerGetAxis(SDL_GameController *, SDL_GameControllerAxis axis) {
	double value = 0;
	switch(axis) {
		case SDL_CONTROLLER_AXIS_LEFTX: value = g_pad.LeftThumbstickX; break;
		case SDL_CONTROLLER_AXIS_LEFTY: value = -g_pad.LeftThumbstickY; break;
		case SDL_CONTROLLER_AXIS_RIGHTX: value = g_pad.RightThumbstickX; break;
		case SDL_CONTROLLER_AXIS_RIGHTY: value = -g_pad.RightThumbstickY; break;
		case SDL_CONTROLLER_AXIS_TRIGGERLEFT: value = g_pad.LeftTrigger; break;
		case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: value = g_pad.RightTrigger; break;
		default: break;
	}
	return Sint16(std::clamp(value, -1.0, 1.0) * 32767.0);
}

} // extern "C"
