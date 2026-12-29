"""Puts what host.cpp includes into a folder: Bridge.h with its own port, so tests can run side by side, and the bridge's
part of CanConf.h, as the firmware has it now.   prepare.py <gauge project> <folder> <port>"""
import re
import sys

p, d, port = sys.argv[1:]
c = open(p + "/CanConf.h", encoding="utf-8").read()
a = c.index("enum : uint8_t { CC_LOCAL_NONE,")
b = c.index("  ccTxBusy = false;", c.index("static void ccSend(", a))
with open(d + "/local1.inc", "w", encoding="utf-8") as f:
    f.write(c[a:b] + '  printf("BUG: local answer sent to the bus\\n");\n}\n')
a = c.index("// The bridge's side. req and out must stay valid")
b = c.index("static uint32_t ccHereDueMs", a)
with open(d + "/local2.inc", "w", encoding="utf-8") as f:
    f.write(c[a:b])
s, n = re.subn(r"(BR_PORT\s*=\s*)20300;", r"\g<1>%s;" % port, open(p + "/Bridge.h", encoding="utf-8").read())
assert n == 1, "BR_PORT not found in Bridge.h"
with open(d + "/Bridge.h", "w", encoding="utf-8") as f:
    f.write(s)
