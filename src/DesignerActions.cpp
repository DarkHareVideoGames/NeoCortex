#include "generated/DesignerLayout.h"

namespace panel { namespace ui {
namespace {
Point inside(Rect rect) {
    return {int16_t(rect.x + rect.w / 2), int16_t(rect.y + rect.h / 2)};
}
Point foot(unsigned n) { return inside(footer(n)); }
}

// Translate the closed action set into the original controller entry points.
// Controller guards, long presses and write confirmations remain in main.cpp.
Point target(Page page, Hit hit) {
    switch (hit.action) {
        case Action::ScreenNavigate:
            switch (hit.arg) {
                case 0: return {160, 92}; // Performance opens the browser
                case 1: return foot(2); // Performance opens the chain
                case 2: return {160, 16}; // settings shortcut
                case 3: return {83, 84}; // Settings opens Bluetooth
                case 4: return foot(0); // return to Performance
                case 5: return foot(3); // chain opens Save
                default: break;
            }
            break;
        case Action::PresetPrevious: case Action::TunerClose: case Action::PresetBack:
        case Action::ParameterBack: case Action::PresetCancel: case Action::BluetoothBack:
        case Action::KeyboardCancel: case Action::ConfirmCancel: return foot(0);
        case Action::PresetNext: case Action::TunerReference: case Action::ParameterRevert:
        case Action::PresetSave: case Action::KeyboardErase: return foot(1);
        case Action::TunerMute: case Action::ParameterMore: case Action::PresetCopy: return foot(2);
        case Action::TunerOpen: case Action::ParameterSave: case Action::PresetRename:
        case Action::BluetoothAlias: case Action::KeyboardContinue: case Action::ConfirmAccept: return foot(3);
        case Action::PresetScroll: case Action::BluetoothScroll: return foot(1 + hit.arg);
        case Action::PresetChoose: return inside(listRow(hit.arg));
        case Action::EffectToggle: if (page == Page::Signal) return inside(chainRow(hit.arg)); break;
        case Action::SettingsLock: return {237, 84};
        case Action::SettingsCalibrate: return {83, 125};
        case Action::SettingsDiagnostics: return {237, 125};
        case Action::BluetoothScan: return inside(bluetoothAction(0, 0));
        case Action::BluetoothConnect: return inside(bluetoothAction(0, 1));
        case Action::BluetoothDisconnect: return inside(bluetoothAction(0, 2));
        case Action::BluetoothAuto: return inside(bluetoothAction(1, 0));
        case Action::BluetoothRelease: return inside(bluetoothAction(1, 1));
        case Action::BluetoothForget: return inside(bluetoothAction(1, 2));
        case Action::BluetoothSelect: return inside(deviceRow(hit.arg));
        case Action::KeyboardKey: return inside(key(hit.arg));
        default: break;
    }
    return {-1, -1};
}
} }
