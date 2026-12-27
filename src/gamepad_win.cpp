// gamepad_win.cpp — Windows 手柄输入轮询（实验性功能：手柄键位显示）
// 零新依赖策略：
//   - XInput：动态加载系统 DLL（xinput1_4 → xinput1_3 → xinput9_1_0），不链接任何库
//   - DirectInput：dinput8.dll 为 Windows 自带，仅链接 SDK 的 dinput8.lib + dxguid.lib
// 优先 XInput（有标准按键布局）；仅当 XInput 未检测到手柄时才走 DirectInput 通用映射。
//
// DirectInput 说明：不修改设备量程（SetProperty），改为读取实际量程后在软件侧归一化；
// 全部候选设备都会轮询，只有"相对首次基线出现状态变化"的设备才激活（恒值幽灵/虚拟设备
// 永不激活）；候选存在但尚未产生输入时返回 pending（不显示 UI、不当作断开）。
#include "gamepad.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <xinput.h>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
// ── XInput 动态加载 ────────────────────────────────────────────────
using XInputGetStateFn = DWORD(WINAPI *)(DWORD, XINPUT_STATE *);

HMODULE s_xiDll = nullptr;
XInputGetStateFn s_xiGetState = nullptr;

bool loadXInput()
{
    if (s_xiGetState)
        return true;
    // Win8+ 自带 xinput1_4；Win7 需要 1_3 或 9_1_0（9_1_0 系统自带但功能最简）
    const wchar_t *names[] = {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"};
    for (const wchar_t *name : names)
    {
        s_xiDll = LoadLibraryW(name);
        if (!s_xiDll)
            continue;
        s_xiGetState = reinterpret_cast<XInputGetStateFn>(GetProcAddress(s_xiDll, "XInputGetState"));
        if (s_xiGetState)
            return true;
        FreeLibrary(s_xiDll);
        s_xiDll = nullptr;
    }
    return false;
}

// ── DirectInput ────────────────────────────────────────────────────
LPDIRECTINPUT8 s_dinput = nullptr;

// 候选设备：全部保留（含恒值幽灵、暂时读失败的设备），轮询时逐个读取；
// 不以轴值健康度否决设备，而用"相对首次读数的状态变化"决定是否激活。
struct DiPad
{
    LPDIRECTINPUTDEVICE8 dev = nullptr;
    LONG axMin[6] = {}; // 各轴实际量程（仅 axPresent=true 时有效）
    LONG axMax[6] = {};
    bool axPresent[6] = {};    // GetProperty(DIPROP_RANGE) 成功的轴才存在；不存在的轴忽略（DI 对缺失轴恒报 0）
    LONG initAxis[6] = {};     // 首次成功读数（归一化）作为激活基线
    BYTE initButtons[32] = {}; // 首次成功读数（原始按钮字节）
    DWORD initPov = 0;         // 首次成功读数（原始 POV）
    bool initValid = false;    // 是否已有基线；初始试读失败时由后续轮询成功时补记
};
std::vector<DiPad> s_diPads;
int s_diActive = -1; // 当前激活候选下标；-1 表示无

// 归一化后的轴量程：摇杆/其他轴 -1000..1000；单极扳机（axMin>=0）0..1000。
// 死区/方向判定统一用归一化值，20% 以下视为静止
constexpr LONG kDiDeadzone = 200;

// 枚举回调：收集所有类型匹配的设备 GUID（不在此处停止），由 initDirectInput 逐个创建候选。
BOOL CALLBACK enumGameCtrl(LPCDIDEVICEINSTANCE inst, LPVOID context)
{
    // 只接受真实游戏设备类型：跳过 SUPPLEMENTAL/DEVICECTRL 等系统虚拟设备
    const DWORD t = inst->dwDevType & 0xFF;
    if (t != DI8DEVTYPE_GAMEPAD && t != DI8DEVTYPE_JOYSTICK && t != DI8DEVTYPE_DRIVING && t != DI8DEVTYPE_FLIGHT &&
        t != DI8DEVTYPE_1STPERSON && t != DI8DEVTYPE_REMOTE)
        return DIENUM_CONTINUE;
    auto *guids = static_cast<std::vector<GUID> *>(context);
    guids->push_back(inst->guidInstance);
    return DIENUM_CONTINUE;
}

// 读取 6 个标准轴（lX/lY/lZ/lRx/lRy/lRz）的实际量程；GetProperty 失败或量程非法视为该轴不存在
// （DirectInput 对缺失轴恒报 0；若按默认 0..65535 归一化会把 0 误映射为满偏左/上）。
// 不做轴健康否决：量程只影响归一化，不影响候选是否保留。
void readDiRanges(LPDIRECTINPUTDEVICE8 dev, LONG axMin[6], LONG axMax[6], bool axPresent[6])
{
    const DWORD kAxisOffsets[6] = {DIJOFS_X, DIJOFS_Y, DIJOFS_Z, DIJOFS_RX, DIJOFS_RY, DIJOFS_RZ};
    for (int i = 0; i < 6; ++i)
    {
        DIPROPRANGE range = {};
        range.diph.dwSize = sizeof(DIPROPRANGE);
        range.diph.dwHeaderSize = sizeof(DIPROPHEADER);
        range.diph.dwObj = kAxisOffsets[i];
        range.diph.dwHow = DIPH_BYOFFSET;
        HRESULT hr = dev->GetProperty(DIPROP_RANGE, &range.diph);
        if (SUCCEEDED(hr) && range.lMin < range.lMax)
        {
            axMin[i] = range.lMin;
            axMax[i] = range.lMax;
            axPresent[i] = true;
        }
        else
        {
            axMin[i] = 0;
            axMax[i] = 65535;
            axPresent[i] = false;
        }
    }
}

// 软件归一化：单极扳机（unipolar）→ 0..1000；其余 → -1000..1000；量程非法返回 0
LONG normDiAxis(LONG raw, LONG mn, LONG mx, bool unipolar)
{
    if (mn >= mx)
        return 0;
    const long long span = static_cast<long long>(mx) - static_cast<long long>(mn);
    const long long offset = static_cast<long long>(raw) - static_cast<long long>(mn);
    if (unipolar)
    {
        const long long v = offset * 1000 / span; // 松 0、满 1000；>200（约 20% 行程）触发
        if (v < 0)
            return 0;
        if (v > 1000)
            return 1000;
        return static_cast<LONG>(v);
    }
    const long long v = offset * 2000 / span - 1000;
    if (v < -1000)
        return -1000;
    if (v > 1000)
        return 1000;
    return static_cast<LONG>(v);
}

// 6 轴归一化：x/y/rx/ry 固定 -1000..1000；lZ/lRz 若 axMin>=0 按单极扳机 0..1000，
// axMin<0（如部分 Logitech 双极扳机）仍按 -1000..1000
void normDiState(const DiPad &pad, const DIJOYSTATE2 &js, LONG ax[6])
{
    const LONG raw[6] = {js.lX, js.lY, js.lZ, js.lRx, js.lRy, js.lRz};
    for (int i = 0; i < 6; ++i)
    {
        if (!pad.axPresent[i])
        {
            ax[i] = 0; // 缺失轴：恒为静止，不产生方向/扳机输入
            continue;
        }
        const bool unipolar = (i == 2 || i == 5) && pad.axMin[i] >= 0;
        ax[i] = normDiAxis(raw[i], pad.axMin[i], pad.axMax[i], unipolar);
    }
}

// 读取候选当前状态：Poll（DI_NOEFFECT=不支持轮询，不算失败）→ 丢失/未获取时 Acquire 并补一次
// Poll → GetDeviceState；若 Poll 未报未获取而 GetDeviceState 仍返回 NOTACQUIRED/INPUTLOST，
// 再 Acquire 重试一次（个别设备未获取时 Poll 只返回 DI_NOEFFECT）
bool readDiState(DiPad &pad, DIJOYSTATE2 &js)
{
    HRESULT hr = pad.dev->Poll();
    if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED)
    {
        hr = pad.dev->Acquire();
        if (SUCCEEDED(hr))
            hr = pad.dev->Poll(); // Acquire 后补一次 Poll，确保 GetDeviceState 读到刷新后的状态
    }
    if (FAILED(hr))
        return false;
    js = DIJOYSTATE2();
    hr = pad.dev->GetDeviceState(sizeof(js), &js);
    if (hr == DIERR_NOTACQUIRED || hr == DIERR_INPUTLOST)
    {
        if (SUCCEEDED(pad.dev->Acquire()))
        {
            pad.dev->Poll();
            hr = pad.dev->GetDeviceState(sizeof(js), &js);
        }
    }
    return SUCCEEDED(hr);
}

// 记录首次成功读到的状态作为激活基线
void recordDiInit(DiPad &pad, const DIJOYSTATE2 &js, const LONG ax[6])
{
    std::memcpy(pad.initButtons, js.rgbButtons, sizeof(pad.initButtons));
    pad.initPov = js.rgdwPOV[0];
    for (int i = 0; i < 6; ++i)
        pad.initAxis[i] = ax[i];
    pad.initValid = true;
}

// 纯状态变化：任一按钮字节变化、任一归一化轴相对基线变化超过死区、或 POV 变化。
// 恒值幽灵（轴/按钮/POV 全不变）永不满足；初始已按住的按钮算基线（需松开或再按一次）。
bool diStateChanged(const DiPad &pad, const DIJOYSTATE2 &js, const LONG ax[6])
{
    if (std::memcmp(js.rgbButtons, pad.initButtons, sizeof(pad.initButtons)) != 0)
        return true;
    for (int i = 0; i < 6; ++i)
    {
        if (abs(ax[i] - pad.initAxis[i]) > kDiDeadzone)
            return true;
    }
    return js.rgdwPOV[0] != pad.initPov;
}

// DirectInput 通用按键映射：0-3→ABXY，4→LB，5→RB，6→Back，7→Start，8→L3，9→R3
// （不同厂商布局不一，实验功能按最常见的排列尽力映射）
void mapDiButtons(const BYTE *rgb, GamepadState &out)
{
    static const int map[10] = {GP_A, GP_B, GP_X, GP_Y, GP_LB, GP_RB, GP_BACK, GP_START, GP_L3, GP_R3};
    for (int i = 0; i < 10; ++i)
        out.buttons[map[i]] = (rgb[i] & 0x80) != 0;
}

// 轴映射全部使用归一化值：摇杆 -1000..1000（±200 死区）；单极扳机 0..1000（>200 触发）；
// 双极扳机 -1000..1000（>200 触发）。POV 用原始值。
void mapDiAxes(const LONG ax[6], DWORD pov, GamepadState &out)
{
    out.buttons[GP_LS_LEFT] = ax[0] < -kDiDeadzone;
    out.buttons[GP_LS_RIGHT] = ax[0] > kDiDeadzone;
    out.buttons[GP_LS_UP] = ax[1] < -kDiDeadzone;
    out.buttons[GP_LS_DOWN] = ax[1] > kDiDeadzone;
    out.buttons[GP_RS_LEFT] = ax[3] < -kDiDeadzone;
    out.buttons[GP_RS_RIGHT] = ax[3] > kDiDeadzone;
    out.buttons[GP_RS_UP] = ax[4] < -kDiDeadzone;
    out.buttons[GP_RS_DOWN] = ax[4] > kDiDeadzone;
    out.buttons[GP_LT] = ax[2] > kDiDeadzone;
    out.buttons[GP_RT] = ax[5] > kDiDeadzone;
    // POV 帽 → 方向键（0=上 9000=右 18000=下 27000=左，0xFFFF=居中）
    out.buttons[GP_DPAD_UP] = pov == 0 || pov == 31500 || pov == 4500;
    out.buttons[GP_DPAD_RIGHT] = pov == 9000 || pov == 4500 || pov == 13500;
    out.buttons[GP_DPAD_DOWN] = pov == 18000 || pov == 13500 || pov == 22500;
    out.buttons[GP_DPAD_LEFT] = pov == 27000 || pov == 22500 || pov == 31500;
}

// 以当前状态填充 connected=true 的 DI 输出（pending=false）
void fillDiOutput(const DIJOYSTATE2 &js, const LONG ax[6], GamepadState &out)
{
    out = GamepadState();
    mapDiButtons(js.rgbButtons, out);
    mapDiAxes(ax, js.rgdwPOV[0], out);
    out.controllerIndex = -2;
    out.isXInput = false;
    out.connected = true;
}

bool initDirectInput()
{
    if (!s_diPads.empty())
        return true;
    if (s_dinput)
    {
        s_dinput->Release();
        s_dinput = nullptr;
    }
    s_diActive = -1;
    HRESULT hr = DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8, reinterpret_cast<void **>(&s_dinput), nullptr);
    if (FAILED(hr) || !s_dinput)
    {
        if (s_dinput)
            s_dinput->Release();
        s_dinput = nullptr;
        return false;
    }

    std::vector<GUID> guids;
    if (FAILED(s_dinput->EnumDevices(DI8DEVCLASS_GAMECTRL, enumGameCtrl, &guids, DIEDFL_ATTACHEDONLY)))
        guids.clear();

    // 保留所有创建/配置成功的候选：初始读失败的也保留（可能重插/稍后恢复，由轮询补记基线）；
    // 只有全部候选创建/配置失败时才认为无 DirectInput 后端。
    for (const GUID &guid : guids)
    {
        LPDIRECTINPUTDEVICE8 dev = nullptr;
        if (FAILED(s_dinput->CreateDevice(guid, &dev, nullptr)) || !dev)
        {
            if (dev)
                dev->Release();
            continue;
        }
        if (FAILED(dev->SetDataFormat(&c_dfDIJoystick2)))
        {
            dev->Release();
            continue;
        }
        // 后台 + 非独占：不干扰游戏本身读手柄
        if (FAILED(dev->SetCooperativeLevel(nullptr, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND)))
        {
            dev->Release();
            continue;
        }
        DiPad pad;
        pad.dev = dev;
        readDiRanges(dev, pad.axMin, pad.axMax, pad.axPresent);
        DIJOYSTATE2 js = {};
        if (readDiState(pad, js))
        {
            LONG ax[6] = {};
            normDiState(pad, js, ax);
            recordDiInit(pad, js, ax);
        }
        else
        {
            pad.initValid = false; // 保留候选：后续轮询/重插恢复时再记录基线
        }
        s_diPads.push_back(pad);
    }

    if (s_diPads.empty())
    {
        s_dinput->Release();
        s_dinput = nullptr;
        return false; // 没有可用候选：释放 s_dinput，避免失败路径泄漏
    }
    return true;
}

// DirectInput 轮询：已激活设备优先（可读即 connected，空闲不被当断开）；否则扫描全部候选，
// 只有相对基线发生变化时才激活；有候选可读但均未激活 → pending；全部读失败/激活设备丢失 → false。
bool pollDirectInput(GamepadState &out)
{
    out = GamepadState();
    bool activeLost = false;
    if (s_diActive >= 0 && s_diActive < static_cast<int>(s_diPads.size()))
    {
        DiPad &pad = s_diPads[static_cast<size_t>(s_diActive)];
        DIJOYSTATE2 js = {};
        if (readDiState(pad, js))
        {
            LONG ax[6] = {};
            normDiState(pad, js, ax);
            fillDiOutput(js, ax, out); // 可读即保持 connected（即使当前无输入）；pending=false
            return true;
        }
        // 当前激活设备读失败：记 activeLost，清除激活并继续扫描其它候选（可能切换设备）
        activeLost = true;
        s_diActive = -1;
    }

    bool anyReadOk = false;
    for (int idx = 0; idx < static_cast<int>(s_diPads.size()); ++idx)
    {
        DiPad &pad = s_diPads[static_cast<size_t>(idx)];
        DIJOYSTATE2 js = {};
        if (!readDiState(pad, js))
            continue;
        anyReadOk = true;
        LONG ax[6] = {};
        normDiState(pad, js, ax);
        if (!pad.initValid)
        {
            // 首次成功读到状态：记为基线并跳过本轮激活（初始已按住的键也属于基线，需松开或再按）
            recordDiInit(pad, js, ax);
            continue;
        }
        if (!diStateChanged(pad, js, ax))
            continue; // 恒值幽灵/空闲真手柄：相对基线无变化不激活
        s_diActive = idx;
        fillDiOutput(js, ax, out);
        return true;
    }

    if (activeLost)
        return false; // 让 pollGamepad 发一次性断开事件（即使其它候选本轮可读且仅 pending）
    if (anyReadOk)
    {
        out = GamepadState();
        out.pending = true; // 候选存在但尚未产生输入：不显示 UI、不当作断开
        out.connected = false;
        return true;
    }
    return false; // 所有候选都读失败：真正无设备
}

// ── XInput 状态映射 ────────────────────────────────────────────────
bool xiHasInput(const XINPUT_STATE &st)
{
    if (st.Gamepad.wButtons != 0)
        return true;
    if (st.Gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD || st.Gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD)
        return true;
    return abs(st.Gamepad.sThumbLX) > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE ||
           abs(st.Gamepad.sThumbLY) > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE ||
           abs(st.Gamepad.sThumbRX) > XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE ||
           abs(st.Gamepad.sThumbRY) > XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
}

void mapXInput(const XINPUT_STATE &st, GamepadState &out)
{
    const WORD b = st.Gamepad.wButtons;
    out.buttons[GP_A] = b & XINPUT_GAMEPAD_A;
    out.buttons[GP_B] = b & XINPUT_GAMEPAD_B;
    out.buttons[GP_X] = b & XINPUT_GAMEPAD_X;
    out.buttons[GP_Y] = b & XINPUT_GAMEPAD_Y;
    out.buttons[GP_DPAD_UP] = b & XINPUT_GAMEPAD_DPAD_UP;
    out.buttons[GP_DPAD_DOWN] = b & XINPUT_GAMEPAD_DPAD_DOWN;
    out.buttons[GP_DPAD_LEFT] = b & XINPUT_GAMEPAD_DPAD_LEFT;
    out.buttons[GP_DPAD_RIGHT] = b & XINPUT_GAMEPAD_DPAD_RIGHT;
    out.buttons[GP_LB] = b & XINPUT_GAMEPAD_LEFT_SHOULDER;
    out.buttons[GP_RB] = b & XINPUT_GAMEPAD_RIGHT_SHOULDER;
    out.buttons[GP_L3] = b & XINPUT_GAMEPAD_LEFT_THUMB;
    out.buttons[GP_R3] = b & XINPUT_GAMEPAD_RIGHT_THUMB;
    out.buttons[GP_START] = b & XINPUT_GAMEPAD_START;
    out.buttons[GP_BACK] = b & XINPUT_GAMEPAD_BACK;
    out.buttons[GP_LT] = st.Gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    out.buttons[GP_RT] = st.Gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    out.buttons[GP_LS_LEFT] = st.Gamepad.sThumbLX < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
    out.buttons[GP_LS_RIGHT] = st.Gamepad.sThumbLX > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
    out.buttons[GP_LS_UP] = st.Gamepad.sThumbLY > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
    out.buttons[GP_LS_DOWN] = st.Gamepad.sThumbLY < -XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
    out.buttons[GP_RS_LEFT] = st.Gamepad.sThumbRX < -XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
    out.buttons[GP_RS_RIGHT] = st.Gamepad.sThumbRX > XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
    out.buttons[GP_RS_UP] = st.Gamepad.sThumbRY > XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
    out.buttons[GP_RS_DOWN] = st.Gamepad.sThumbRY < -XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
}

// 上次活跃的手柄编号：双柄场景下优先保持显示当前正在操作的那只
DWORD s_activePad = static_cast<DWORD>(-1);
// 上一轮是否有手柄在线：断开后的首次轮询返回一次 connected=false 的"断开事件"，
// 供 UI 显示"手柄未连接"提示后隐藏
bool s_wasConnected = false;

// 断开事件：仅在线→离线切换时返回 true（out 已重置为默认 disconnected 状态）
bool emitDisconnectEvent()
{
    if (s_wasConnected)
    {
        s_wasConnected = false;
        return true;
    }
    return false;
}
} // namespace

bool initGamepad()
{
    bool ok = loadXInput();
    ok = initDirectInput() || ok;
    return ok;
}

void shutdownGamepad()
{
    for (DiPad &pad : s_diPads)
    {
        if (pad.dev)
        {
            pad.dev->Unacquire();
            pad.dev->Release();
            pad.dev = nullptr;
        }
    }
    s_diPads.clear();
    s_diActive = -1;
    if (s_dinput)
    {
        s_dinput->Release();
        s_dinput = nullptr;
    }
    if (s_xiDll)
    {
        FreeLibrary(s_xiDll);
        s_xiDll = nullptr;
    }
    s_xiGetState = nullptr;
    s_activePad = static_cast<DWORD>(-1);
    s_wasConnected = false;
}

bool pollGamepad(GamepadState &out)
{
    out = GamepadState();
    if (!s_xiGetState)
    {
        if (pollDirectInput(out))
        {
            if (out.connected)
                s_wasConnected = true; // pending 不置为已连接
            return true;
        }
        return emitDisconnectEvent();
    }

    bool anyConnected = false;
    bool activeHasInput = false;
    DWORD firstConnected = static_cast<DWORD>(-1);
    XINPUT_STATE states[XUSER_MAX_COUNT] = {};

    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
    {
        if (s_xiGetState(i, &states[i]) == ERROR_SUCCESS)
        {
            if (firstConnected == static_cast<DWORD>(-1))
                firstConnected = i;
            anyConnected = true;
            if (i == s_activePad && xiHasInput(states[i]))
                activeHasInput = true;
        }
    }

    if (!anyConnected)
    {
        // XInput 刚断开时 s_wasConnected 仍为 true：若 DI 仅 pending，也要先发一次断开事件
        const bool hadConnection = s_wasConnected;
        if (pollDirectInput(out))
        {
            if (out.connected)
            {
                s_wasConnected = true;
                return true;
            }
            if (out.pending && !hadConnection)
                return true; // 之前未连接 + DI 仅 pending：静默等待首次输入
        }
        out = GamepadState(); // 断开事件必须是不带 pending 的默认 disconnected 状态
        return emitDisconnectEvent();
    }

    // 选中策略：活跃手柄仍有输入 → 继续；否则选任意有输入的手柄；再否则选最近活跃或第一个连接的
    DWORD chosen = static_cast<DWORD>(-1);
    if (s_activePad != static_cast<DWORD>(-1) && activeHasInput)
    {
        chosen = s_activePad;
    }
    else
    {
        for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
        {
            if (xiHasInput(states[i]))
            {
                chosen = i;
                break;
            }
        }
        if (chosen == static_cast<DWORD>(-1))
        {
            bool activeStillConnected = s_activePad != static_cast<DWORD>(-1) &&
                                        s_xiGetState(s_activePad, &states[s_activePad]) == ERROR_SUCCESS;
            chosen = activeStillConnected ? s_activePad : firstConnected;
        }
    }
    if (chosen == static_cast<DWORD>(-1))
        return false;
    s_activePad = chosen;
    mapXInput(states[chosen], out);
    out.controllerIndex = static_cast<int>(chosen);
    out.isXInput = true;
    out.connected = true;
    s_wasConnected = true;
    return true;
}
