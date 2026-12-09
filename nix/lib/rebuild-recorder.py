# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# rebuild-recorder.py - stands in for the compiler in a recipe build, writes down each command and an empty output
import json, os, sys, time

args = sys.argv[1:]
rec = {"directory": os.getcwd(), "arguments": [os.environ["PD_REAL_CC"]] + args, "t": time.time_ns()}
d = os.environ["PD_RECORD_DIR"]
path = os.path.join(d, "%d-%d.json" % (os.getpid(), len(os.listdir(d))))
with open(path + ".tmp", "w") as f:
    json.dump(rec, f)
os.rename(path + ".tmp", path)
if "-o" in args:
    open(args[args.index("-o") + 1], "w").close()
