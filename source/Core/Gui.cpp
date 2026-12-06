#include "Gui.h"
#include "Core.h"
#include "GameInput.h"
#include "Log.h"
#include "Modules.h"
#include "Patch.h"
#include "Theme.h"
#include <Windows.h>
#include <d3d11.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "d3d11.lib")

// The game draws the frame and presents from scimitar::GfxSwapChain::Present (sub_944D10) on its render thread.
// That call is redirected to PresentHook, which draws ImGui on top of the back buffer first. The render target view
// is created and released every frame so nothing holds the back buffer when the game calls ResizeBuffers.
//
// Input: keyboard messages are queued by a window procedure on the game's main thread and fed to ImGui on the render
// thread. The game reads the mouse through DirectInput with the Windows cursor hidden, so the GUI cursor is moved by
// the game's own mouse deltas. While the window is open the game's pads are locked.
namespace Gui
{
	namespace
	{
		// push 0; push eax; push ecx; call [IDXGISwapChain::Present] in GfxSwapChain::Present
		constexpr uintptr_t PresentCallAddr = 0x944D42;

		struct Callback
		{
			std::string Owner;
			// Sidebar group, panels only
			std::string Category;
			std::string Title;
			CP_RenderFunc Render;
			void* UserData;
		};

		struct WindowMessage
		{
			UINT Message;
			WPARAM WParam;
			LPARAM LParam;
		};

		struct Settings
		{
			int ToggleKey = VK_INSERT;
			float FontScale = 1.0f;
			bool ShowFPS = false;
		} Settings;

		std::mutex CallbacksMutex;
		std::vector<Callback> Panels;
		std::vector<Callback> Overlays;

		struct Keybind
		{
			std::string Owner;
			std::string Name;
			// <Module>.<Name> in [Keybinds]
			std::string ConfigKey;
			int Key;
			CP_KeybindFunc Callback;
			void* UserData;
		};

		struct PresentCallback
		{
			std::string Owner;
			CP_PresentFunc Callback;
			void* UserData;
		};

		std::mutex KeybindsMutex;
		std::vector<Keybind> Keybinds;

		std::mutex PresentCallbacksMutex;
		std::vector<PresentCallback> PresentCallbacks;

		std::mutex MessagesMutex;
		std::vector<WindowMessage> Messages;

		std::atomic<bool> Open = false;
		// Which key the next key press is assigned to: the open key, a keybind index or nothing
		constexpr int NotCapturing = -2;
		constexpr int CapturingToggleKey = -1;
		std::atomic<int> CapturingKey = NotCapturing;

		ID3D11Device* Device = nullptr;
		ID3D11DeviceContext* Context = nullptr;
		HWND Window = nullptr;
		WNDPROC OriginalWndProc = nullptr;
		bool Initialized = false;
		bool InitializeFailed = false;
		bool WasOpen = false;
		float CursorX = 0.0f;
		float CursorY = 0.0f;
		LARGE_INTEGER Frequency = {};
		LARGE_INTEGER LastFrameTime = {};
		std::string ImGuiIniPath;
		// Module enable states edited in the settings tab, applied on the next start
		std::vector<bool> ModuleEnabledEdits;

		std::string GetKeyName(int virtualKey)
		{
			UINT scanCode = MapVirtualKeyW(virtualKey, MAPVK_VK_TO_VSC);

			switch (virtualKey)
			{
			case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
			case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_DIVIDE: case VK_NUMLOCK:
				// Extended key, without the flag these are named after the numpad keys
				scanCode |= 0x100;
				break;
			}

			char name[64] = {};

			if (!GetKeyNameTextA(scanCode << 16, name, sizeof(name)))
			{
				snprintf(name, sizeof(name), "Key 0x%02X", virtualKey);
			}

			return name;
		}

		ImGuiKey ToImGuiKey(WPARAM virtualKey)
		{
			if (virtualKey >= '0' && virtualKey <= '9')
			{
				return (ImGuiKey)(ImGuiKey_0 + (virtualKey - '0'));
			}

			if (virtualKey >= 'A' && virtualKey <= 'Z')
			{
				return (ImGuiKey)(ImGuiKey_A + (virtualKey - 'A'));
			}

			if (virtualKey >= VK_F1 && virtualKey <= VK_F12)
			{
				return (ImGuiKey)(ImGuiKey_F1 + (virtualKey - VK_F1));
			}

			if (virtualKey >= VK_NUMPAD0 && virtualKey <= VK_NUMPAD9)
			{
				return (ImGuiKey)(ImGuiKey_Keypad0 + (virtualKey - VK_NUMPAD0));
			}

			switch (virtualKey)
			{
			case VK_TAB: return ImGuiKey_Tab;
			case VK_LEFT: return ImGuiKey_LeftArrow;
			case VK_RIGHT: return ImGuiKey_RightArrow;
			case VK_UP: return ImGuiKey_UpArrow;
			case VK_DOWN: return ImGuiKey_DownArrow;
			case VK_PRIOR: return ImGuiKey_PageUp;
			case VK_NEXT: return ImGuiKey_PageDown;
			case VK_HOME: return ImGuiKey_Home;
			case VK_END: return ImGuiKey_End;
			case VK_INSERT: return ImGuiKey_Insert;
			case VK_DELETE: return ImGuiKey_Delete;
			case VK_BACK: return ImGuiKey_Backspace;
			case VK_SPACE: return ImGuiKey_Space;
			case VK_RETURN: return ImGuiKey_Enter;
			case VK_ESCAPE: return ImGuiKey_Escape;
			case VK_SHIFT: return ImGuiKey_LeftShift;
			case VK_CONTROL: return ImGuiKey_LeftCtrl;
			case VK_MENU: return ImGuiKey_LeftAlt;
			case VK_DECIMAL: return ImGuiKey_KeypadDecimal;
			case VK_DIVIDE: return ImGuiKey_KeypadDivide;
			case VK_MULTIPLY: return ImGuiKey_KeypadMultiply;
			case VK_SUBTRACT: return ImGuiKey_KeypadSubtract;
			case VK_ADD: return ImGuiKey_KeypadAdd;
			case VK_OEM_MINUS: return ImGuiKey_Minus;
			case VK_OEM_PLUS: return ImGuiKey_Equal;
			case VK_OEM_PERIOD: return ImGuiKey_Period;
			case VK_OEM_COMMA: return ImGuiKey_Comma;
			}

			return ImGuiKey_None;
		}

		void RunKeybinds(int key)
		{
			std::vector<Keybind> pressed;

			{
				std::lock_guard lock(KeybindsMutex);

				for (const Keybind& keybind : Keybinds)
				{
					if (keybind.Key == key)
					{
						pressed.push_back(keybind);
					}
				}
			}

			for (const Keybind& keybind : pressed)
			{
				try
				{
					keybind.Callback(keybind.UserData);
				}
				catch (...)
				{
					Log::Write(keybind.Owner.c_str(), CP_LOG_ERROR, "Exception in keybind %s", keybind.Name.c_str());
				}
			}
		}

		LRESULT CALLBACK WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
		{
			bool keyDown = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
			// Bit 30 is set for auto repeat
			bool firstPress = keyDown && !(lParam & (1 << 30));

			int capturing = CapturingKey;

			if (firstPress && capturing != NotCapturing)
			{
				// Esc cancels, Backspace unbinds a keybind
				if (wParam != VK_ESCAPE)
				{
					if (capturing == CapturingToggleKey)
					{
						if (wParam != VK_BACK)
						{
							Settings.ToggleKey = (int)wParam;
							Core::GetConfig().SetInt("GUI", "ToggleKey", Settings.ToggleKey);
						}
					}
					else
					{
						std::lock_guard lock(KeybindsMutex);

						if (capturing < (int)Keybinds.size())
						{
							Keybind& keybind = Keybinds[capturing];
							keybind.Key = wParam == VK_BACK ? 0 : (int)wParam;
							Core::GetConfig().SetInt("Keybinds", keybind.ConfigKey.c_str(), keybind.Key);
						}
					}
				}

				CapturingKey = NotCapturing;

				return 0;
			}

			if (firstPress && (int)wParam == Settings.ToggleKey)
			{
				Open = !Open;

				return 0;
			}

			if (!Open)
			{
				if (firstPress)
				{
					RunKeybinds((int)wParam);
				}

				return CallWindowProcW(OriginalWndProc, window, message, wParam, lParam);
			}

			switch (message)
			{
			case WM_KEYDOWN:
			case WM_KEYUP:
			case WM_CHAR:
			{
				std::lock_guard lock(MessagesMutex);
				Messages.push_back({ message, wParam, lParam });

				return 0;
			}

			// Still passed on so Alt+Tab and Alt+F4 work
			case WM_SYSKEYDOWN:
			case WM_SYSKEYUP:
			case WM_SETFOCUS:
			case WM_KILLFOCUS:
			{
				std::lock_guard lock(MessagesMutex);
				Messages.push_back({ message, wParam, lParam });

				break;
			}
			}

			return CallWindowProcW(OriginalWndProc, window, message, wParam, lParam);
		}

		void ProcessMessages(ImGuiIO& io)
		{
			std::vector<WindowMessage> messages;

			{
				std::lock_guard lock(MessagesMutex);
				messages.swap(Messages);
			}

			for (const WindowMessage& message : messages)
			{
				switch (message.Message)
				{
				case WM_KEYDOWN:
				case WM_KEYUP:
				case WM_SYSKEYDOWN:
				case WM_SYSKEYUP:
				{
					bool down = message.Message == WM_KEYDOWN || message.Message == WM_SYSKEYDOWN;

					switch (message.WParam)
					{
					case VK_SHIFT: io.AddKeyEvent(ImGuiMod_Shift, down); break;
					case VK_CONTROL: io.AddKeyEvent(ImGuiMod_Ctrl, down); break;
					case VK_MENU: io.AddKeyEvent(ImGuiMod_Alt, down); break;
					}

					ImGuiKey key = ToImGuiKey(message.WParam);

					if (key != ImGuiKey_None)
					{
						io.AddKeyEvent(key, down);
					}

					break;
				}

				case WM_CHAR:
					io.AddInputCharacterUTF16((unsigned short)message.WParam);
					break;

				case WM_SETFOCUS:
					io.AddFocusEvent(true);
					break;

				case WM_KILLFOCUS:
					io.AddFocusEvent(false);
					break;
				}
			}
		}

		void UpdateMouse(ImGuiIO& io, bool open)
		{
			if (!open)
			{
				io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);

				for (int button = 0; button < 3; button++)
				{
					io.AddMouseButtonEvent(button, false);
				}

				return;
			}

			if (!WasOpen)
			{
				CursorX = io.DisplaySize.x * 0.5f;
				CursorY = io.DisplaySize.y * 0.5f;
			}

			GameInput::KeyboardInput* input = GameInput::GetKeyboardInput();

			if (input)
			{
				CursorX = std::clamp(CursorX + (float)input->MouseDeltaX, 0.0f, io.DisplaySize.x);
				CursorY = std::clamp(CursorY + (float)input->MouseDeltaY, 0.0f, io.DisplaySize.y);

				io.AddMouseButtonEvent(0, (input->MouseLeft & 0x80) != 0);
				io.AddMouseButtonEvent(1, (input->MouseRight & 0x80) != 0);
				io.AddMouseButtonEvent(2, (input->MouseMiddle & 0x80) != 0);

				if (input->ScrollDelta)
				{
					io.AddMouseWheelEvent(0.0f, (float)input->ScrollDelta / WHEEL_DELTA);
				}
			}

			io.AddMousePosEvent(CursorX, CursorY);
		}

		bool TryLoadFont(ImGuiIO& io, const std::filesystem::path& font)
		{
			std::error_code error;

			if (!std::filesystem::exists(font, error))
			{
				return false;
			}

			std::u8string path = font.u8string();

			return io.Fonts->AddFontFromFileTTF(reinterpret_cast<const char*>(path.c_str()), 18.0f) != nullptr;
		}

		void LoadFont(ImGuiIO& io)
		{
			// The game's own UI font, falls back to Segoe UI and then ImGui's built-in font
			if (TryLoadFont(io, Core::GetDirectory() / L"data" / L"Fonts" / L"AbstergoSans.ttf"))
			{
				return;
			}

			Log::Write("Core", CP_LOG_WARNING, "GUI: data\\Fonts\\AbstergoSans.ttf not found, using Segoe UI");

			wchar_t windowsDirectory[MAX_PATH];
			GetWindowsDirectoryW(windowsDirectory, MAX_PATH);

			if (TryLoadFont(io, std::filesystem::path(windowsDirectory) / L"Fonts" / L"segoeui.ttf"))
			{
				return;
			}

			io.Fonts->AddFontDefault();
		}

		bool Initialize(IDXGISwapChain* swapChain)
		{
			if (FAILED(swapChain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&Device))))
			{
				Log::Write("Core", CP_LOG_ERROR, "GUI: swap chain has no D3D11 device, the GUI is disabled");

				return false;
			}

			Device->GetImmediateContext(&Context);

			DXGI_SWAP_CHAIN_DESC desc;
			swapChain->GetDesc(&desc);
			Window = desc.OutputWindow;

			IMGUI_CHECKVERSION();
			ImGui::CreateContext();

			ImGuiIO& io = ImGui::GetIO();
			ImGuiIniPath = (Core::GetDirectory() / L"imgui.ini").string();
			io.IniFilename = ImGuiIniPath.c_str();
			io.LogFilename = nullptr;
			io.BackendPlatformName = "CommunityPatches";
			io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

			ImGui::StyleColorsDark();
			Theme::Apply(ImGui::GetStyle());
			LoadFont(io);

			if (!ImGui_ImplDX11_Init(Device, Context))
			{
				Log::Write("Core", CP_LOG_ERROR, "GUI: ImGui DX11 backend failed to initialize, the GUI is disabled");

				return false;
			}

			OriginalWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(Window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WndProc)));

			QueryPerformanceFrequency(&Frequency);
			QueryPerformanceCounter(&LastFrameTime);

			ModuleEnabledEdits.clear();

			for (const Modules::Entry& entry : Modules::GetEntries())
			{
				ModuleEnabledEdits.push_back(entry.Enabled);
			}

			Log::Write("Core", CP_LOG_INFO, "GUI ready, %s opens it", GetKeyName(Settings.ToggleKey).c_str());

			return true;
		}

		void RenderCallbacks(const std::vector<Callback>& callbacks)
		{
			for (const Callback& callback : callbacks)
			{
				try
				{
					callback.Render(callback.UserData);
				}
				catch (...)
				{
					Log::Write(callback.Owner.c_str(), CP_LOG_ERROR, "Exception in GUI callback");
				}
			}
		}

		void RenderFPS()
		{
			ImGui::SetNextWindowPos(ImVec2(4.0f, 4.0f));
			ImGui::SetNextWindowBgAlpha(0.35f);

			ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
				ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;

			if (ImGui::Begin("##FPS", nullptr, flags))
			{
				ImGuiIO& io = ImGui::GetIO();
				ImGui::Text("%.0f FPS (%.2f ms)", io.Framerate, 1000.0f / io.Framerate);
			}

			ImGui::End();
		}

		void RenderSettingsPanel()
		{
			ImGui::SeparatorText("Window");

			std::string keyLabel = CapturingKey == CapturingToggleKey ? "Press a key (Esc to cancel)" : GetKeyName(Settings.ToggleKey);
			keyLabel += "##ToggleKey";

			if (ImGui::Button(keyLabel.c_str(), ImVec2(240.0f, 0.0f)))
			{
				CapturingKey = CapturingToggleKey;
			}

			ImGui::SameLine();
			ImGui::TextUnformatted("Open / close key");

			ImGui::SetNextItemWidth(240.0f);
			ImGui::SliderFloat("Text size", &Settings.FontScale, 0.5f, 2.5f, "%.2f");

			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				Core::GetConfig().SetFloat("GUI", "FontScale", Settings.FontScale);
			}

			if (ImGui::Checkbox("Show FPS counter", &Settings.ShowFPS))
			{
				Core::GetConfig().SetBool("GUI", "ShowFPS", Settings.ShowFPS);
			}

			ImGui::SeparatorText("Modules");
			ImGui::TextDisabled("Enabling or disabling a module takes effect after restarting the game.");

			const std::vector<Modules::Entry>& entries = Modules::GetEntries();

			if (ImGui::BeginTable("##Modules", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
			{
				ImGui::TableSetupColumn("Enabled", ImGuiTableColumnFlags_WidthFixed);
				ImGui::TableSetupColumn("Module");
				ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed);
				ImGui::TableHeadersRow();

				for (size_t i = 0; i < entries.size() && i < ModuleEnabledEdits.size(); i++)
				{
					const Modules::Entry& entry = entries[i];
					bool enabled = ModuleEnabledEdits[i];

					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::PushID((int)i);

					if (ImGui::Checkbox("##Enabled", &enabled))
					{
						ModuleEnabledEdits[i] = enabled;
						Core::GetConfig().SetBool("Modules", entry.Key.c_str(), enabled);
					}

					ImGui::PopID();
					ImGui::TableNextColumn();
					ImGui::Text("%s %s", entry.Name.c_str(), entry.Version.c_str());

					if (!entry.Description.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
					{
						ImGui::SetTooltip("%s", entry.Description.c_str());
					}

					ImGui::TableNextColumn();

					if (entry.Loaded)
					{
						ImGui::TextUnformatted("Loaded");
					}
					else if (!entry.Enabled)
					{
						ImGui::TextDisabled("Disabled");
					}
					else
					{
						ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Failed, see log");
					}
				}

				ImGui::EndTable();
			}
		}

		void RenderKeybindsPanel()
		{
			std::vector<Keybind> keybinds;

			{
				std::lock_guard lock(KeybindsMutex);
				keybinds = Keybinds;
			}

			if (keybinds.empty())
			{
				ImGui::TextDisabled("No module has keybinds.");

				return;
			}

			ImGui::TextDisabled("Click a key to change it, then press the new key. Esc cancels, Backspace unbinds.");

			if (ImGui::BeginTable("##Keybinds", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
			{
				std::string owner;

				for (size_t i = 0; i < keybinds.size(); i++)
				{
					const Keybind& keybind = keybinds[i];

					if (keybind.Owner != owner)
					{
						owner = keybind.Owner;
						ImGui::TableNextRow();
						ImGui::TableNextColumn();
						ImGui::SeparatorText(owner.c_str());
						ImGui::TableNextColumn();
					}

					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(keybind.Name.c_str());
					ImGui::TableNextColumn();

					std::string label = CapturingKey == (int)i ? "Press a key" : keybind.Key ? GetKeyName(keybind.Key) : "Unbound";
					label += "##Keybind" + std::to_string(i);

					if (ImGui::Button(label.c_str(), ImVec2(200.0f, 0.0f)))
					{
						CapturingKey = (int)i;
					}
				}

				ImGui::EndTable();
			}
		}

		// Sidebar entries of the core's own panels
		constexpr char CoreCategory[] = "Community Patches";
		constexpr char KeybindsPanelID[] = "Core/Keybinds";
		constexpr char SettingsPanelID[] = "Core/Settings";

		// "<Owner>/<Title>" of the panel shown next to the sidebar, saved as [GUI] SelectedPanel
		std::string SelectedPanel;

		std::string GetPanelID(const Callback& panel)
		{
			return panel.Owner + "/" + panel.Title;
		}

		// Known categories in a fixed order, the rest alphabetically, "Other" last
		std::vector<std::string> GetCategories(const std::vector<Callback>& panels)
		{
			static const char* const knownOrder[] = { CP_CATEGORY_FIXES, CP_CATEGORY_GRAPHICS, CP_CATEGORY_PERFORMANCE, CP_CATEGORY_DEVELOPER };

			std::vector<std::string> categories;
			std::vector<std::string> others;

			for (const char* category : knownOrder)
			{
				if (std::any_of(panels.begin(), panels.end(), [category](const Callback& panel) { return panel.Category == category; }))
				{
					categories.push_back(category);
				}
			}

			for (const Callback& panel : panels)
			{
				bool known = std::find(std::begin(knownOrder), std::end(knownOrder), panel.Category) != std::end(knownOrder);

				if (!known && panel.Category != CP_CATEGORY_OTHER && std::find(others.begin(), others.end(), panel.Category) == others.end())
				{
					others.push_back(panel.Category);
				}
			}

			std::sort(others.begin(), others.end());
			categories.insert(categories.end(), others.begin(), others.end());

			if (std::any_of(panels.begin(), panels.end(), [](const Callback& panel) { return panel.Category == CP_CATEGORY_OTHER; }))
			{
				categories.push_back(CP_CATEGORY_OTHER);
			}

			return categories;
		}

		void SidebarEntry(const char* label, const std::string& id)
		{
			if (Theme::MenuItem(label, SelectedPanel == id))
			{
				SelectedPanel = id;
				Core::GetConfig().SetString("GUI", "SelectedPanel", SelectedPanel.c_str());
			}
		}

		void RenderMainWindow(const std::vector<Callback>& panels)
		{
			ImGui::SetNextWindowPos(ImVec2(40.0f, 40.0f), ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowSize(ImVec2(860.0f, 560.0f), ImGuiCond_FirstUseEver);

			bool open = true;

			// The game's menus have no title bars, the title and the close prompt are drawn in the window
			if (ImGui::Begin("Community Patches", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse))
			{
				Theme::Title("Community Patches");

				ImGuiStyle& style = ImGui::GetStyle();
				float footerHeight = ImGui::GetTextLineHeight() + style.FramePadding.y * 2.0f + style.ItemSpacing.y * 2.0f;

				// A panel of a module that is gone, or nothing selected yet: the first panel, else the settings
				bool selectedExists = SelectedPanel == KeybindsPanelID || SelectedPanel == SettingsPanelID ||
					std::any_of(panels.begin(), panels.end(), [](const Callback& panel) { return GetPanelID(panel) == SelectedPanel; });

				if (!selectedExists)
				{
					SelectedPanel = panels.empty() ? SettingsPanelID : GetPanelID(panels.front());
				}

				Theme::BeginMenu("##Sidebar", ImVec2(ImGui::GetFontSize() * 11.0f, -footerHeight));

				for (const std::string& category : GetCategories(panels))
				{
					Theme::MenuHeader(category.c_str());

					for (const Callback& panel : panels)
					{
						if (panel.Category == category)
						{
							std::string label = panel.Title + "##" + panel.Owner;
							SidebarEntry(label.c_str(), GetPanelID(panel));

							if (panel.Title != panel.Owner && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
							{
								ImGui::SetTooltip("%s module", panel.Owner.c_str());
							}
						}
					}
				}

				Theme::MenuHeader(CoreCategory);
				SidebarEntry("Keybinds##Core", KeybindsPanelID);
				SidebarEntry("Settings##Core", SettingsPanelID);

				Theme::EndMenu();

				ImGui::SameLine();

				ImGui::BeginChild("##Panel", ImVec2(0.0f, -footerHeight), ImGuiChildFlags_AlwaysUseWindowPadding);

				if (SelectedPanel == KeybindsPanelID)
				{
					RenderKeybindsPanel();
				}
				else if (SelectedPanel == SettingsPanelID)
				{
					RenderSettingsPanel();
				}
				else
				{
					for (const Callback& panel : panels)
					{
						if (GetPanelID(panel) == SelectedPanel)
						{
							RenderCallbacks({ panel });
							break;
						}
					}
				}

				ImGui::EndChild();

				ImGui::Dummy(ImVec2(0.0f, style.ItemSpacing.y * 0.5f));

				if (Theme::KeyHint("close", GetKeyName(Settings.ToggleKey).c_str()))
				{
					open = false;
				}
			}

			ImGui::End();

			if (!open)
			{
				Open = false;
			}
		}

		void RenderFrame(IDXGISwapChain* swapChain)
		{
			if (InitializeFailed)
			{
				return;
			}

			if (!Initialized)
			{
				Initialized = Initialize(swapChain);
				InitializeFailed = !Initialized;

				if (!Initialized)
				{
					return;
				}
			}

			ID3D11Texture2D* backBuffer = nullptr;

			if (FAILED(swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))))
			{
				return;
			}

			D3D11_TEXTURE2D_DESC backBufferDesc;
			backBuffer->GetDesc(&backBufferDesc);

			ID3D11RenderTargetView* renderTarget = nullptr;
			HRESULT result = Device->CreateRenderTargetView(backBuffer, nullptr, &renderTarget);
			backBuffer->Release();

			if (FAILED(result))
			{
				return;
			}

			ImGuiIO& io = ImGui::GetIO();
			io.DisplaySize = ImVec2((float)backBufferDesc.Width, (float)backBufferDesc.Height);

			LARGE_INTEGER now;
			QueryPerformanceCounter(&now);
			io.DeltaTime = std::max((float)(now.QuadPart - LastFrameTime.QuadPart) / (float)Frequency.QuadPart, 0.0001f);
			LastFrameTime = now;

			ImGui::GetStyle().FontScaleMain = Settings.FontScale * std::max(io.DisplaySize.y / 1080.0f, 0.5f);

			bool open = Open;

			if (open)
			{
				GameInput::SetInputLocked(true);
			}
			else if (WasOpen)
			{
				GameInput::SetInputLocked(false);
				io.ClearInputKeys();
			}

			io.MouseDrawCursor = open;

			ProcessMessages(io);
			UpdateMouse(io, open);

			std::vector<Callback> panels;
			std::vector<Callback> overlays;

			{
				std::lock_guard lock(CallbacksMutex);
				panels = Panels;
				overlays = Overlays;
			}

			ImGui_ImplDX11_NewFrame();
			ImGui::NewFrame();

			if (Settings.ShowFPS)
			{
				RenderFPS();
			}

			RenderCallbacks(overlays);

			if (open)
			{
				RenderMainWindow(panels);
			}

			ImGui::Render();

			ID3D11RenderTargetView* previousRenderTarget = nullptr;
			ID3D11DepthStencilView* previousDepthStencil = nullptr;
			Context->OMGetRenderTargets(1, &previousRenderTarget, &previousDepthStencil);

			Context->OMSetRenderTargets(1, &renderTarget, nullptr);
			ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

			Context->OMSetRenderTargets(1, &previousRenderTarget, previousDepthStencil);

			if (previousRenderTarget)
			{
				previousRenderTarget->Release();
			}

			if (previousDepthStencil)
			{
				previousDepthStencil->Release();
			}

			renderTarget->Release();

			WasOpen = open;
		}

		void RunPresentCallbacks(IDXGISwapChain* swapChain, CP_PresentPhase phase, HRESULT result)
		{
			std::vector<PresentCallback> callbacks;

			{
				std::lock_guard lock(PresentCallbacksMutex);
				callbacks = PresentCallbacks;
			}

			for (const PresentCallback& callback : callbacks)
			{
				try
				{
					callback.Callback(callback.UserData, swapChain, phase, result);
				}
				catch (...)
				{
					Log::Write(callback.Owner.c_str(), CP_LOG_ERROR, "Exception in present callback");
				}
			}
		}

		HRESULT __stdcall PresentHook(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags)
		{
			RenderFrame(swapChain);
			RunPresentCallbacks(swapChain, CP_PRESENT_BEFORE, S_OK);

			HRESULT result = swapChain->Present(syncInterval, flags);

			RunPresentCallbacks(swapChain, CP_PRESENT_AFTER, result);

			return result;
		}
	}

	void Install()
	{
		const IniFile& config = Core::GetConfig();
		Settings.ToggleKey = config.GetInt("GUI", "ToggleKey", VK_INSERT);
		Settings.FontScale = config.GetFloat("GUI", "FontScale", 1.0f);
		Settings.ShowFPS = config.GetBool("GUI", "ShowFPS", false);
		SelectedPanel = config.GetString("GUI", "SelectedPanel", "");

		// mov edx, [ecx]; push 0; push eax; push ecx; mov ecx, [edx+20h]; call ecx
		// -> push 0; push eax; push ecx; call PresentHook; nop; nop
		const uint8_t expected[] = { 0x8B, 0x11, 0x6A, 0x00, 0x50, 0x51, 0x8B, 0x4A, 0x20, 0xFF, 0xD1 };
		uint8_t bytes[] = { 0x6A, 0x00, 0x50, 0x51, 0xE8, 0x00, 0x00, 0x00, 0x00, 0x90, 0x90 };
		*reinterpret_cast<int32_t*>(bytes + 5) = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&PresentHook) - (PresentCallAddr + 9));

		if (!Patch::Bytes("Core", PresentCallAddr, expected, bytes, sizeof(bytes)))
		{
			Log::Write("Core", CP_LOG_ERROR, "GUI: Present patch failed, the GUI is disabled");
		}
	}

	void AddPanel(const char* owner, const char* category, const char* title, CP_RenderFunc render, void* userData)
	{
		std::lock_guard lock(CallbacksMutex);
		Panels.push_back({ owner, category && *category ? category : CP_CATEGORY_OTHER, title ? title : owner, render, userData });
	}

	void AddOverlay(const char* owner, CP_RenderFunc render, void* userData)
	{
		std::lock_guard lock(CallbacksMutex);
		Overlays.push_back({ owner, "", "", render, userData });
	}

	void AddKeybind(const char* owner, const char* name, int defaultKey, CP_KeybindFunc callback, void* userData)
	{
		std::string configKey = std::string(owner) + "." + name;
		int key = Core::GetConfig().GetInt("Keybinds", configKey.c_str(), defaultKey);

		std::lock_guard lock(KeybindsMutex);
		Keybinds.push_back({ owner, name, configKey, key, callback, userData });
	}

	void AddPresentCallback(const char* owner, CP_PresentFunc callback, void* userData)
	{
		std::lock_guard lock(PresentCallbacksMutex);
		PresentCallbacks.push_back({ owner, callback, userData });
	}

	void RemoveOwner(const char* owner)
	{
		{
			std::lock_guard lock(CallbacksMutex);

			std::erase_if(Panels, [owner](const Callback& callback) { return callback.Owner == owner; });
			std::erase_if(Overlays, [owner](const Callback& callback) { return callback.Owner == owner; });
		}

		{
			std::lock_guard lock(KeybindsMutex);
			std::erase_if(Keybinds, [owner](const Keybind& keybind) { return keybind.Owner == owner; });
		}

		std::lock_guard lock(PresentCallbacksMutex);
		std::erase_if(PresentCallbacks, [owner](const PresentCallback& callback) { return callback.Owner == owner; });
	}

	bool IsOpen()
	{
		return Open;
	}

	void* GetDevice()
	{
		return Initialized ? Device : nullptr;
	}
}
