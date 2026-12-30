# probe_posix.py
# Faro: how much of your Claude plan is left, on every computer you use.
#
# Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
# Date: December 14, 2026
# SPDX-License-Identifier: GPL-2.0-only
#
# Runs on the Linux or macOS computer whose Claude account is measured: Faro feeds it to
# "python3 -" through standard input, locally or over SSH. It reads the sign-in Claude Code
# keeps on that computer (a file on Linux, the login keychain on macOS), asks Anthropic for the
# usage of the plan and prints one line of JSON with percentages and reset times only. The
# token never leaves the computer and nothing is written to disk. Standard library only.
import json
import os
import shutil
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request

USAGE_URL = "https://api.anthropic.com/api/oauth/usage"


def config_dir():
    return os.environ.get("CLAUDE_CONFIG_DIR") or os.path.join(os.path.expanduser("~"), ".claude")


def read_sign_in():
    """The claudeAiOauth block Claude Code keeps, or None when this user never signed in."""
    path = os.path.join(config_dir(), ".credentials.json")
    text = None
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            text = f.read()
    elif sys.platform == "darwin":
        r = subprocess.run(["security", "find-generic-password", "-s", "Claude Code-credentials", "-w"],
                           capture_output=True, text=True, timeout=20)
        text = r.stdout if r.returncode == 0 else None
    if not text:
        return None
    return json.loads(text).get("claudeAiOauth")


def renew():
    """Asks Claude Code to renew its access token (print mode, no settings, no session kept).
    A local command: no model turn, nothing spent from the plan."""
    home = os.path.expanduser("~")
    claude = None
    for c in (os.path.join(home, ".local", "bin", "claude"), os.path.join(home, ".claude", "local", "claude"),
              shutil.which("claude")):
        if c and os.access(c, os.X_OK):
            claude = c
            break
    if not claude:
        raise RuntimeError("NOCLAUDE")
    subprocess.run([claude, "-p", "/usage", "--setting-sources=", "--no-session-persistence"], cwd=home,
                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=90)


def ipv4_only():
    """IPv4 only: with a broken IPv6 route a request waits for its whole timeout."""
    real = socket.getaddrinfo

    def v4(host, *args, **kwargs):
        found = [a for a in real(host, *args, **kwargs) if a[0] == socket.AF_INET]
        return found or real(host, *args, **kwargs)
    socket.getaddrinfo = v4


def main():
    out = {"ok": False}
    try:
        c = read_sign_in()
        if not c or not c.get("accessToken"):
            raise RuntimeError("NOLOGIN")
        now = int(time.time())
        if int(c.get("expiresAt", 0)) // 1000 < now + 120:
            renew()
            c = read_sign_in() or {}
            if int(c.get("expiresAt", 0)) // 1000 < now:
                raise RuntimeError("EXPIRED")
        out["plan"] = c.get("subscriptionType")
        out["tier"] = c.get("rateLimitTier")
        if c.get("refreshTokenExpiresAt"):
            out["login_ends"] = int(c["refreshTokenExpiresAt"]) // 1000
        ipv4_only()
        rq = urllib.request.Request(USAGE_URL, headers={
            "Authorization": "Bearer " + c["accessToken"],
            "anthropic-beta": "oauth-2025-04-20",
            "User-Agent": "claude-code/2.1"})
        try:
            with urllib.request.urlopen(rq, timeout=20) as r:
                u = json.loads(r.read().decode("utf-8"))
        except urllib.error.HTTPError as e:
            # refused: the sign-in was revoked or ended before its time
            raise RuntimeError("EXPIRED" if e.code in (401, 403) else "NET " + str(e))
        except OSError as e:
            raise RuntimeError("NET " + str(e))
        five, week = u.get("five_hour"), u.get("seven_day")
        if five is None and week is None:
            raise RuntimeError("REPLY " + json.dumps(u)[:150])
        if five:
            out["s5h"], out["s5h_reset"] = five.get("utilization"), five.get("resets_at")
        if week:
            out["week"], out["week_reset"] = week.get("utilization"), week.get("resets_at")
        # Weekly limits of one model (Fable, for one), when the plan has them: m1_*, m2_*.
        k = 0
        for lim in u.get("limits") or []:
            name = ((lim.get("scope") or {}).get("model") or {}).get("display_name")
            if k == 2 or lim.get("kind") != "weekly_scoped" or not name:
                continue
            k += 1
            pct = lim.get("percent_precise")
            out["m%d_name" % k] = name
            out["m%d" % k] = lim.get("percent") if pct is None else pct
            out["m%d_reset" % k] = lim.get("resets_at")
        out["ok"] = True
    except Exception as e:
        out["error"] = " ".join(str(e).split())[:200] or type(e).__name__
    print(json.dumps(out, separators=(",", ":")))


main()
