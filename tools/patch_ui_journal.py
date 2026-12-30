# -*- coding: utf-8 -*-
"""一次性补丁：把「操作记录」页接进侧栏与页面分发（ui.cpp）。

跑完可删。设计上只做精确字符串替换，替换不到就报出来，避免静默改坏。
"""
import io
import sys

P = r"D:\mywork\asancleanup\win32\src\ui.cpp"
s = io.open(P, encoding="utf-8").read()
miss = []


def rep(old, new):
    global s
    if old not in s:
        miss.append(old.splitlines()[0][:60])
        return
    s = s.replace(old, new)


rep("static D2D1_RECT_F g_nav[3]{};", "static D2D1_RECT_F g_nav[4]{};")
rep("static const NavDef kNav[3] = {", "static const NavDef kNav[4] = {")
rep('''    { L"重复文件", L"\\uE8C8", L"同样的东西存了几份" },
};''', '''    { L"重复文件", L"\\uE8C8", L"同样的东西存了几份" },
    { L"操作记录", L"\\uE7C3", L"动过什么、有没有回来" },
};''')

rep("    for (int i = 0; i < 3; ++i)\n    {\n        float y = 118.0f",
    "    for (int i = 0; i < 4; ++i)\n    {\n        float y = 118.0f")
rep("    for (int i = 0; i < 3; ++i)\n    {\n        bool on = (g_page == i);",
    "    for (int i = 0; i < 4; ++i)\n    {\n        bool on = (g_page == i);")
rep("    for (int i = 0; i < 3; ++i)\n    {\n        if (InRect(g_nav[i], x, y))",
    "    for (int i = 0; i < 4; ++i)\n    {\n        if (InRect(g_nav[i], x, y))")
rep("if (page < 0 || page > 2 || page == g_page) return;",
    "if (page < 0 || page > 3 || page == g_page) return;")

rep("""    case 0: StartupLayout(); break;
    case 1: DiskLayout(); break;
    default: DupLayout(); break;""",
    """    case 0: StartupLayout(); break;
    case 1: DiskLayout(); break;
    case 2: DupLayout(); break;
    default: JournalLayout(); break;""")

rep("""    case 0: StartupPaint(rt); break;
    case 1: DiskPaint(rt); break;
    default: DupPaint(rt); break;""",
    """    case 0: StartupPaint(rt); break;
    case 1: DiskPaint(rt); break;
    case 2: DupPaint(rt); break;
    default: JournalPaint(rt); break;""")

rep("""    case 0: return StartupClick(x, y, right);
    case 1: return DiskClick(x, y, right);
    default: return DupClick(x, y, right);""",
    """    case 0: return StartupClick(x, y, right);
    case 1: return DiskClick(x, y, right);
    case 2: return DupClick(x, y, right);
    default: return JournalClick(x, y, right);""")

rep("""    case 0: StartupDblClick(x, y); break;
    case 1: DiskDblClick(x, y); break;
    default: DupDblClick(x, y); break;""",
    """    case 0: StartupDblClick(x, y); break;
    case 1: DiskDblClick(x, y); break;
    case 2: DupDblClick(x, y); break;
    default: break;""")

rep("""    case 0: StartupMove(x, y); break;
    case 1: DiskMove(x, y); break;
    default: DupMove(x, y); break;""",
    """    case 0: StartupMove(x, y); break;
    case 1: DiskMove(x, y); break;
    case 2: DupMove(x, y); break;
    default: JournalMove(x, y); break;""")

rep("""    case 0: return StartupWheel(x, y, delta);
    case 1: return DiskWheel(x, y, delta);
    default: return DupWheel(x, y, delta);""",
    """    case 0: return StartupWheel(x, y, delta);
    case 1: return DiskWheel(x, y, delta);
    case 2: return DupWheel(x, y, delta);
    default: return JournalWheel(x, y, delta);""")

rep("""    case 0: return StartupKey(vk, ctrl, shift);
    case 1: return DiskKey(vk, ctrl, shift);
    default: return DupKey(vk, ctrl, shift);""",
    """    case 0: return StartupKey(vk, ctrl, shift);
    case 1: return DiskKey(vk, ctrl, shift);
    case 2: return DupKey(vk, ctrl, shift);
    default: return false;""")

rep("""    case 0: StartupActivate(); break;
    case 1: DiskActivate(); break;
    default: DupActivate(); break;""",
    """    case 0: StartupActivate(); break;
    case 1: DiskActivate(); break;
    case 2: DupActivate(); break;
    default: JournalActivate(); break;""")

rep("""    case 0: return StartupCaptured();
    case 1: return DiskCaptured();
    default: return DupCaptured();""",
    """    case 0: return StartupCaptured();
    case 1: return DiskCaptured();
    case 2: return DupCaptured();
    default: return JournalCaptured();""")

rep("""    case 0: StartupDragTo(x, y); break;
    case 1: DiskDragTo(x, y); break;
    default: DupDragTo(x, y); break;""",
    """    case 0: StartupDragTo(x, y); break;
    case 1: DiskDragTo(x, y); break;
    case 2: DupDragTo(x, y); break;
    default: JournalDragTo(x, y); break;""")

rep("""    case 0: StartupRelease(x, y); break;
    case 1: DiskRelease(x, y); break;
    default: DupRelease(x, y); break;""",
    """    case 0: StartupRelease(x, y); break;
    case 1: DiskRelease(x, y); break;
    case 2: DupRelease(x, y); break;
    default: JournalRelease(x, y); break;""")

rep("""    case 0: StartupMove(-1000.0f, -1000.0f); break;
    case 1: DiskMove(-1000.0f, -1000.0f); break;
    default: DupMove(-1000.0f, -1000.0f); break;""",
    """    case 0: StartupMove(-1000.0f, -1000.0f); break;
    case 1: DiskMove(-1000.0f, -1000.0f); break;
    case 2: DupMove(-1000.0f, -1000.0f); break;
    default: JournalMove(-1000.0f, -1000.0f); break;""")

io.open(P, "w", encoding="utf-8", newline="\n").write(s)
print("patched" if not miss else "MISSED: %s" % miss)
