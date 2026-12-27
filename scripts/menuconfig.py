#!/usr/bin/env python3
"""Small curses menuconfig for fbdesk.

Only the standard library is used.  Running ``make menuconfig`` writes
.config and regenerates src/build_config.h.
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_build_config import (  # noqa: E402
    OFF_TIMEOUTS,
    load_config,
    save_config,
    write_header,
)

TIMEOUT_LABELS = {
    30: "30s", 60: "1m", 180: "3m", 300: "5m",
    600: "10m", 1800: "30m", 0: "never",
}
ACCENT_NAMES = ["blue", "green", "violet", "amber"]


def addstr(stdscr, y, x, text, attr=0):
    try:
        stdscr.addstr(y, x, text, attr)
    except Exception:
        pass


def safe_addstr(stdscr, y, x, text, attr=0):
    h, w = stdscr.getmaxyx()
    if y < 0 or y >= h or x < 0 or x >= w:
        return
    addstr(stdscr, y, x, str(text)[: max(0, w - x - 1)], attr)


def draw_frame(stdscr, title, selected, items, help_text):
    import curses

    stdscr.erase()
    h, w = stdscr.getmaxyx()
    safe_addstr(stdscr, 0, 2, title, curses.A_BOLD)
    safe_addstr(stdscr, 1, 2, "-" * min(60, max(1, w - 4)))
    for idx, (label, value) in enumerate(items):
        y = 3 + idx
        if y >= h - 3:
            break
        attr = curses.A_REVERSE if idx == selected else 0
        if idx == selected:
            safe_addstr(stdscr, y, 0, " " * max(0, w - 1), attr)
        safe_addstr(stdscr, y, 2, label, attr)
        if value:
            safe_addstr(stdscr, y, max(26, w // 2), value, attr)
    safe_addstr(stdscr, max(0, h - 2), 2, help_text)
    stdscr.refresh()


def top_menu(stdscr, cfg):
    import curses

    selected = 0
    items = [
        ("configs", "defaults for the built binary"),
        ("apps", "compile-time applications"),
    ]
    while True:
        menu = []
        for key, label in items:
            menu.append((label, "--->"))
        libc = "( ) glibc   (X) musl" if cfg["CONFIG_LIBC"] == "musl" else "(X) glibc   ( ) musl"
        lang = "[X] Chinese UI" if cfg["CONFIG_LANG_ZH_CN"] == "y" else "[ ] Chinese UI"
        menu.append(("lang-zh-cn", lang))
        menu.append(("libc", libc))
        static = "[X]" if cfg["CONFIG_STATIC"] == "y" else "[ ]"
        menu.append(("static", static))
        menu.append(("save and exit", ""))
        lang_i = len(items)
        libc_i = len(items) + 1
        static_i = len(items) + 2
        draw_frame(
            stdscr,
            "fbdesk configuration",
            selected,
            menu,
            "Up/Down select   Enter toggle/open   q save & exit",
        )
        key = stdscr.getch()
        if key in (curses.KEY_UP, ord("k")):
            selected = (selected - 1) % len(menu)
        elif key in (curses.KEY_DOWN, ord("j")):
            selected = (selected + 1) % len(menu)
        elif key in (curses.KEY_LEFT, curses.KEY_RIGHT):
            if selected == lang_i:
                cfg["CONFIG_LANG_ZH_CN"] = "n" if cfg["CONFIG_LANG_ZH_CN"] == "y" else "y"
            elif selected == libc_i:
                cfg["CONFIG_LIBC"] = "glibc" if cfg["CONFIG_LIBC"] == "musl" else "musl"
            elif selected == static_i:
                cfg["CONFIG_STATIC"] = "n" if cfg["CONFIG_STATIC"] == "y" else "y"
        elif key in (ord("\n"), ord("\r"), ord(" "), curses.KEY_ENTER):
            if selected < len(items):
                if selected == 0:
                    configs_menu(stdscr, cfg)
                else:
                    apps_menu(stdscr, cfg)
            elif selected == lang_i:
                cfg["CONFIG_LANG_ZH_CN"] = "n" if cfg["CONFIG_LANG_ZH_CN"] == "y" else "y"
            elif selected == libc_i:
                cfg["CONFIG_LIBC"] = "glibc" if cfg["CONFIG_LIBC"] == "musl" else "musl"
            elif selected == static_i:
                cfg["CONFIG_STATIC"] = "n" if cfg["CONFIG_STATIC"] == "y" else "y"
            else:
                return
        elif key in (ord("q"), ord("Q")):
            return


def configs_menu(stdscr, cfg):
    import curses

    selected = 0

    def show():
        items = [
            ("default screen off", TIMEOUT_LABELS.get(
                int(cfg["CONFIG_DEFAULT_OFF_TIMEOUT"]),
                str(cfg["CONFIG_DEFAULT_OFF_TIMEOUT"]) + "s")),
            ("default lock screen",
             "[X]" if cfg["CONFIG_DEFAULT_LOCK_SCREEN"] == "y" else "[ ]"),
            ("default bar height", cfg["CONFIG_DEFAULT_BAR_HEIGHT"] + "%"),
            ("default status margin left",
             cfg["CONFIG_DEFAULT_STATUS_MARGIN_LEFT"] + "%"),
            ("default status margin right",
             cfg["CONFIG_DEFAULT_STATUS_MARGIN_RIGHT"] + "%"),
            ("default accent",
             ACCENT_NAMES[int(cfg["CONFIG_DEFAULT_THEME_ACCENT"])]),
        ]
        draw_frame(stdscr, "configs", selected, items,
                   "Enter change   Esc/Left back")

    while True:
        show()
        key = stdscr.getch()
        if key in (curses.KEY_UP, ord("k")):
            selected = (selected - 1) % 6
        elif key in (curses.KEY_DOWN, ord("j")):
            selected = (selected + 1) % 6
        elif key in (27, curses.KEY_LEFT):
            return
        elif key in (ord("\n"), ord("\r"), ord(" "), curses.KEY_ENTER):
            if selected == 0:
                try:
                    i = OFF_TIMEOUTS.index(int(cfg["CONFIG_DEFAULT_OFF_TIMEOUT"]))
                except ValueError:
                    i = 0
                i = (i + 1) % len(OFF_TIMEOUTS)
                cfg["CONFIG_DEFAULT_OFF_TIMEOUT"] = str(OFF_TIMEOUTS[i])
            elif selected == 1:
                cfg["CONFIG_DEFAULT_LOCK_SCREEN"] = (
                    "n" if cfg["CONFIG_DEFAULT_LOCK_SCREEN"] == "y" else "y")
            elif selected == 2:
                n = int(cfg["CONFIG_DEFAULT_BAR_HEIGHT"])
                n = 4 + (n - 4 + 1) % 7
                cfg["CONFIG_DEFAULT_BAR_HEIGHT"] = str(n)
            elif selected == 3:
                n = int(cfg["CONFIG_DEFAULT_STATUS_MARGIN_LEFT"])
                cfg["CONFIG_DEFAULT_STATUS_MARGIN_LEFT"] = str((n + 1) % 16)
            elif selected == 4:
                n = int(cfg["CONFIG_DEFAULT_STATUS_MARGIN_RIGHT"])
                cfg["CONFIG_DEFAULT_STATUS_MARGIN_RIGHT"] = str((n + 1) % 16)
            else:
                n = int(cfg["CONFIG_DEFAULT_THEME_ACCENT"])
                cfg["CONFIG_DEFAULT_THEME_ACCENT"] = str((n + 1) % 4)


def apps_menu(stdscr, cfg):
    import curses

    selected = 0
    while True:
        items = [
            ("terminal", "[X]" if cfg["CONFIG_APP_TERM"] == "y" else "[ ]"),
            ("keyboard", "[X]" if cfg["CONFIG_APP_KEYBOARD"] == "y" else "[ ]"),
        ]
        draw_frame(stdscr, "apps", selected, items,
                   "Enter toggle   Esc back. Keyboard is the on-screen keyboard module.")
        key = stdscr.getch()
        if key in (curses.KEY_UP, ord("k")):
            selected = (selected - 1) % 2
        elif key in (curses.KEY_DOWN, ord("j")):
            selected = (selected + 1) % 2
        elif key in (27, curses.KEY_LEFT):
            return
        elif key in (ord("\n"), ord("\r"), ord(" "), curses.KEY_ENTER):
            if selected == 0:
                cfg["CONFIG_APP_TERM"] = "n" if cfg["CONFIG_APP_TERM"] == "y" else "y"
            else:
                cfg["CONFIG_APP_KEYBOARD"] = "n" if cfg["CONFIG_APP_KEYBOARD"] == "y" else "y"


def main():
    import curses

    if "--dump" in sys.argv:
        cfg = load_config()
        save_config(cfg)
        write_header(cfg)
        print(f"libc={cfg['CONFIG_LIBC']} static={cfg['CONFIG_STATIC']} "
              f"terminal={cfg['CONFIG_APP_TERM']} keyboard={cfg['CONFIG_APP_KEYBOARD']} "
              f"zh_cn={cfg['CONFIG_LANG_ZH_CN']}")
        return

    cfg = load_config()
    curses.wrapper(run_menu, cfg)


def run_menu(stdscr, cfg):
    import curses

    curses.curs_set(0)
    stdscr.keypad(True)
    top_menu(stdscr, cfg)
    save_config(cfg)
    write_header(cfg)


if __name__ == "__main__":
    main()
