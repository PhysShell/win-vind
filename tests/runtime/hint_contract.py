"""Run the hint/command path on Windows with scripted desktop boundaries."""

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


CASES = (
    "selected", "escape", "empty-backspace", "backtrack", "invalid",
    "enter", "no-targets", "uia-error", "retry", "window-escape",
    "mapped-escape", "all-escape", "grid-escape", "atomic-left", "atomic-right",
    "profile-navigation", "profile-f-cancel", "profile-i-cancel",
    "profile-return-insert", "profile-shortcuts", "profile-motion",
    "profile-modifier-release", "profile-f15-hint",
    "queue-independent", "queue-mapped-independent", "queue-cli-deferred",
)


def substitute(root, filename, original, replacement, declaration):
    path = root / "src" / filename
    text = path.read_text(encoding="utf-8")
    if text.count(original) != 1:
        raise RuntimeError(f"Expected one fixture boundary in {filename}: {original}")
    path.write_text(declaration + "\n" + text.replace(original, replacement), encoding="utf-8")


def prepare(source, build, fixture):
    for directory in ("src", "tools", "libs", "res"):
        shutil.copytree(source / directory, build / directory)
    for filename in ("CMakeLists.txt", "LICENSE.txt"):
        shutil.copy2(source / filename, build / filename)
    shutil.copy2(fixture, build / "src" / "main.cpp")

    substitute(build, "bind/mouse/easyclick.cpp",
               "auto hwnd = util::get_foreground_window() ;",
               "auto hwnd = GetDesktopWindow() ;", "")
    substitute(build, "bind/mouse/easyclick.cpp",
               "if(!scan_ui_objects(hwnd, pimpl->scanner_, targets)) {",
               "if(!fixture_scan_targets(targets)) {",
               '#include "bind/mouse/hinter.hpp"\n#include <vector>\n'
               'bool fixture_scan_targets(std::vector<vind::bind::HintTarget>&) ;')
    substitute(build, "bind/mouse/easyclick.cpp",
               "                scan_ui_objects(hwnd, pimpl->scanner_, targets) ;",
               "                fixture_scan_targets(targets) ;", "")
    substitute(build, "bind/mouse/easyclick.cpp",
               "return pimpl->hinter_.select_point(\n                points, hint_texts, matchers, targets,\n                GetAncestor(hwnd, GA_ROOT), pimpl->click_) ;",
               "return pimpl->hinter_.select_point(points, hint_texts, matchers, pimpl->click_) ;", "")
    substitute(build, "bind/mouse/easyclick.cpp",
               "return pimpl->hinter_.select_point(\n                points, hint_texts, matchers, targets, nullptr, pimpl->click_) ;",
               "return pimpl->hinter_.select_point(points, hint_texts, matchers, pimpl->click_) ;", "")
    substitute(build, "bind/mouse/easyclick.cpp",
               "if(!EnumWindows(EnumerateVisibleWindows, reinterpret_cast<LPARAM>(&hwnds))) {",
               "hwnds.push_back(GetDesktopWindow()) ;\n            if(false) {", "")
    substitute(build, "core/inputhub.cpp", "auto raw_input = InputGate::get_instance().pressed_list() ;",
               "return fixture_key(fetched_input, count) ;\n"
               "            auto raw_input = InputGate::get_instance().pressed_list() ;",
               '#include "cmdunit.hpp"\n'
               'bool fixture_key(vind::core::CmdUnit::SPtr&, std::uint16_t&) ;')
    substitute(build, "core/background.cpp", "Sleep(5) ;",
               "return true ;", "")
    substitute(build, "core/inputgate.cpp", "GetAsyncKeyState(key.to_code())",
               "fixture_async_key(key.to_code())", "short fixture_async_key(int) ;")
    substitute(build, "core/inputgate.hpp",
               "            static LRESULT CALLBACK hook_proc(",
               "        public:\n            static LRESULT CALLBACK hook_proc(", "")
    path = build / "src/core/keycode.cpp"
    text = path.read_text(encoding="utf-8")
    if "VkKeyScanW(" not in text:
        raise RuntimeError("Missing keyboard layout boundary")
    path.write_text("#include <windows.h>\nSHORT fixture_key_scan(WCHAR) ;\n"
                    + text.replace("VkKeyScanW(", "fixture_key_scan("), encoding="utf-8")
    substitute(build, "util/winwrap.cpp", "if(!SetCursorPos(x, y)) {",
               "if(!fixture_move(x, y)) {", "bool fixture_move(int, int) ;")
    substitute(build, "util/winwrap.cpp", "if(!InvalidateRect(NULL, NULL, TRUE)) {",
               "if(!fixture_refresh()) {", "bool fixture_refresh() ;")
    substitute(build, "util/screen_textrender.cpp",
               "pimpl->display_dc = util::create_display_dc() ;",
               "pimpl->display_dc.reset(CreateCompatibleDC(nullptr), util::delete_hdc) ;", "")
    substitute(build, "bind/mouse/hinter.cpp", "painter_.draw(text, local, 1, scales_[i]) ;",
               "(void)local ;\n                fixture_draw(text) ;",
               "#include <string>\nvoid fixture_draw(const std::string&) ;")
    substitute(build, "bind/mouse/hinter.cpp",
               "if(!UpdateLayeredWindow(window_.get(), nullptr, &origin_, &size_, dc_.get(),\n"
               "                                    &source, transparent_, nullptr, ULW_COLORKEY)) {",
               "(void)source ;\n            if(!fixture_refresh()) {", "bool fixture_refresh() ;")
    substitute(build, "bind/mouse/hinter.cpp", "ShowWindow(window_.get(), SW_SHOWNOACTIVATE) ;",
               "", "")

    for filename in ("core/inputgate.hpp", "core/inputgate.cpp", "util/mouse.cpp"):
        path = build / "src" / filename
        text = path.read_text(encoding="utf-8")
        if "SendInput(" not in text:
            raise RuntimeError(f"Missing SendInput in {filename}")
        path.write_text('#include <windows.h>\nUINT fixture_send(UINT, LPINPUT, int) ;\n'
                        + text.replace("SendInput(", "fixture_send("), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--case", action="append", choices=CASES)
    args = parser.parse_args()

    workspace = Path(__file__).resolve().parents[2] / "build"
    workspace.mkdir(exist_ok=True)
    fixture = Path(__file__).with_name("hint_contract_main.cpp")
    build = Path(tempfile.mkdtemp(prefix="hint-contract-", dir=workspace))
    print(f"Fixture: {build}", flush=True)
    prepare(args.source.resolve(), build, fixture)
    subprocess.run(
        [args.cmake, "-S", ".", "-B", "out", "-G", "Visual Studio 17 2022",
         "-A", "x64", "-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_CXX_FLAGS=/MP4 /EHsc",
         "-DCMAKE_CXX_FLAGS_DEBUG=/Z7 /Od /Ob0 /RTC1"],
        cwd=build, check=True,
    )
    subprocess.run([args.cmake, "--build", "out", "--config", "Debug"],
                   cwd=build, check=True)
    executable = build / "out/Debug/win-vind.exe"
    failed = False
    for case in args.case or CASES:
        try:
            status = subprocess.run([executable, case], cwd=build, timeout=5)
            if status.returncode not in (0, 1):
                print(f"FAIL {case}: fixture exit {status.returncode}", flush=True)
            failed |= status.returncode != 0
        except subprocess.TimeoutExpired:
            print(f"FAIL {case}: win-vind did not return within five seconds", flush=True)
            failed = True
    raise SystemExit(int(failed))


if __name__ == "__main__":
    main()
