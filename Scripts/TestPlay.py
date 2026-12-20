"""Scenario timelines and judgment for TestPlay.ps1.

Two commands:
  script  Writes the input script one client plays (see Source/FinalsGame/Debug/FinalsInputDriver.cpp).
  judge   Reads the server and client logs of a run and checks them against the criteria below.

Every process logs each Finals character once per frame (Finals.Trace.Movement). The time stamps share
the machine's performance counter, so the server, the actor (who plays the input) and the observer can be
compared at the same moment. Characters are matched across processes by player name; actor names differ.

The criteria were set before measuring (Stage 2-2 plan). Changing a threshold changes what a pass means:
note it in the report.

Every check takes its time window from the input, then requires a gapless trace in that window, then judges
every sample in it. Never pick samples by the value under test: a drop in speed would remove itself.
Inputs are looked up by the scripted event they belong to (find_keys), never as "the next one in the log":
with a record missing, that would be the input of another movement.
A check is Pass, Fail (the samples show a violation) or Incomplete (samples or input records are missing,
or what it is about never happened, so they cannot tell). Only Pass
counts as passed; the exit code is 1 with any Fail, else 2 with any Incomplete.

Runs with the Python that ships with the engine; standard library only.
"""

import argparse
import json
import math
import re
import statistics
import sys

# Mouse counts per degree of yaw: the project keeps the legacy input scales (DefaultInput.ini), so one
# count turns 0.07 (axis sensitivity) x 2.5 (legacy yaw scale) = 0.175 degrees.
DEG_PER_COUNT = 0.07 * 2.5

# --- Scenarios ----------------------------------------------------------------------------------------
# segments    name, keys held, press time, release time (script seconds), expected direction in degrees
#             (0 forward, 90 right, -90 left, 180 back), or None for a move that is played but not judged
# turn        start, end, degrees to the right
# pitch       mouse moves while walking forward: start, end, counts up (+) or down (-)
# stops       segment releases followed by at least 1 s (SETTLE_SEC) of standing still
DEMO_SEGMENTS = [
    ("strafe_left", ["A"], 0.0, 1.5, -90.0),
    ("strafe_right", ["D"], 2.0, 5.0, 90.0),
    ("backward", ["S"], 5.5, 7.0, 180.0),
    ("forward", ["W"], 10.0, 12.0, 0.0),
    ("forward_right", ["W", "D"], 12.5, 14.0, 45.0),
]
# Stays in the observer's view: the four diagonals, and a full turn 4 m from the observer's camera that
# shows the rifle and the hands from every side.
CLOSE_SEGMENTS = [
    ("strafe_left", ["A"], 0.0, 1.0, -90.0),
    ("forward_right", ["W", "D"], 2.0, 3.0, 45.0),
    ("approach", ["W"], 4.0, 4.4, None),
    ("backward_left", ["S", "A"], 9.5, 10.5, -135.0),
    ("backward_right", ["S", "D"], 11.5, 12.5, 135.0),
    ("forward_left", ["W", "A"], 13.5, 14.5, -45.0),
]
MOVES = {
    "Demo": {"segments": DEMO_SEGMENTS, "turn": (8.5, 9.5, 90.0), "pitch": [(10.6, 11.0, 150), (11.3, 11.7, -150)],
             "stops": [7.0, 14.0], "end": 16.0},
    "Close": {"segments": CLOSE_SEGMENTS, "turn": (5.5, 8.5, 360.0), "pitch": [],
              "stops": [1.0, 3.0, 10.5, 12.5, 14.5], "end": 16.0},
}

FOCUS_PRESS = ("W", 0.0)
FOCUS_END = 5.0

# Aiming. First standing still: a plain aim, then one with the mouse moving during the transition. Then every
# direction, out and back: run, aim after AIM_AFTER, stop aiming after AIM_UNTIL, let go after AIM_RUN. Then
# quick clicks while running, a change of direction together with the aim, and starting to run while aiming.
# The order of the directions keeps the path away from the map's poles, which would push the camera in.
AIM = "RightMouseButton"
AIM_AFTER, AIM_UNTIL, AIM_RUN = 0.8, 1.8, 2.8
AIM_DIRECTIONS = [(name, keys, 3.5 + 3.4 * i, angle) for i, (name, keys, angle) in enumerate([
    ("backward", ["S"], 180.0), ("forward", ["W"], 0.0), ("right", ["D"], 90.0), ("left", ["A"], -90.0),
    ("forward_right", ["W", "D"], 45.0), ("backward_left", ["S", "A"], -135.0),
    ("forward_left", ["W", "A"], -45.0), ("backward_right", ["S", "D"], 135.0)])]
AIM_CLICKS = [31.5 + 0.16 * i for i in range(8)]          # 80 ms down, 80 ms up: well inside the 0.2 s transition
AIM_STILL = [(0.5, 1.5), (2.0, 3.0)]
AIM_MOUSE = [(2.05, 2.15, 60), (2.6, 2.8, -60)]
AIM_SCENARIO = (
    [(t, c, AIM) for on, off in AIM_STILL for t, c in ((on, "press"), (off, "release"))]
    + [e for _, keys, t, _ in AIM_DIRECTIONS for e in
       [(t, "press", k) for k in keys] + [(round(t + AIM_AFTER, 3), "press", AIM), (round(t + AIM_UNTIL, 3), "release", AIM)]
       + [(round(t + AIM_RUN, 3), "release", k) for k in keys]]
    + [(31.0, "press", "D")] + [e for t in AIM_CLICKS for e in ((round(t, 3), "press", AIM), (round(t + 0.08, 3), "release", AIM))]
    + [(33.5, "press", AIM), (34.3, "release", AIM), (34.3, "release", "D"), (34.3, "press", "A"), (35.1, "press", AIM),
       (35.1, "release", "A"), (35.1, "press", "D"), (35.9, "release", "D"),
       (36.6, "press", "W"), (37.4, "release", "W"), (37.8, "release", AIM)])
# Losing the focus while running and aiming, the keys still down; then the focus comes back and both work again.
# TestPlay.ps1 switches at 1.2 and 3.0 s. The keys are let go in between.
AIM_FOCUS_SCENARIO = [(0.0, "press", "W"), (0.3, "press", AIM), (2.5, "release", "W"), (2.5, "release", AIM),
                      (3.5, "press", "S"), (3.9, "press", AIM), (4.9, "release", "S"), (4.9, "release", AIM)]
# Looking up and down, 45 degrees either way: standing at the hip, standing aimed, running, walking aimed. Then
# the view moves while the aim goes in and out, and quick clicks while looking up.
POSE_MOUSE = [(0.5, 0.8, 45), (1.8, 2.3, -90), (3.3, 3.6, 45), (4.8, 5.1, 45), (6.1, 6.6, -90), (7.6, 7.9, 45),
              (9.2, 9.5, 45), (11.4, 11.9, -90), (13.6, 13.9, 45), (15.0, 15.3, 45), (16.3, 16.8, -90), (17.8, 18.1, 45),
              (19.4, 19.8, 45), (20.6, 21.0, -45), (21.6, 21.8, 30), (23.8, 24.0, -30)]      # degrees
POSE_CLICKS = [22.2 + 0.16 * i for i in range(8)]
AIM_POSE_SCENARIO = (
    [(4.2, "press", AIM), (8.7, "release", AIM), (8.9, "press", "D"), (11.0, "release", "D"), (11.1, "press", "A"), (13.3, "release", "A"),
     (14.2, "press", "D"), (14.5, "press", AIM), (18.3, "release", "D"), (18.7, "release", AIM),
     (19.5, "press", AIM), (20.7, "release", AIM)]
    + [e for t in POSE_CLICKS for e in ((round(t, 3), "press", AIM), (round(t + 0.08, 3), "release", AIM))])
# When the view is held still: from, until, degrees up, the aim alpha and the relaxed alpha that belong to it
# (None: in between), and what it is called. Judged POSE_SETTLE_SEC after the start.
POSE_HELD = [(0.8, 1.8, 45, 0, 0, "hip_up"), (2.3, 3.3, -45, 0, 0, "hip_down"), (3.6, 4.2, 0, 0, 0, "hip_level"),
             (5.1, 6.1, 45, 1, None, "aim_up"), (6.6, 7.6, -45, 1, None, "aim_down"), (7.9, 8.7, 0, 1, None, "aim_level"),
             (9.5, 11.0, 45, 0, 1, "run_up"), (11.9, 13.3, -45, 0, 1, "run_down"),
             (15.3, 16.3, 45, 1, None, "walk_aim_up"), (16.8, 17.8, -45, 1, None, "walk_aim_down")]
AIM_SCENARIOS = {"Aim": (AIM_SCENARIO, 39.0), "AimFocus": (AIM_FOCUS_SCENARIO, 6.0), "AimPose": (AIM_POSE_SCENARIO, 25.0)}
SCENARIOS = list(MOVES) + ["Focus"] + list(AIM_SCENARIOS)

# --- Criteria -------------------------------------------------------------------------------------------
IDLE_POSITION_CM = 1.0                # the player who gets no input moves less than this...
IDLE_YAW_DEG = 0.5                    # ...and turns less than this
DIRECTION_TOLERANCE_DEG = 20.0        # remote animation direction during a segment
STOP_TO_IDLE_SEC = 0.5                # observer shows standing still this soon after the server stops; both within SETTLE_SEC
FINAL_POSITION_CM = 2.0               # server, actor and observer agree this closely...
FINAL_YAW_DEG = 1.0                   # ...body and drawn mesh...
SETTLE_SEC = 1.0                      # ...this long after the last movement input ended
MAX_SAMPLE_GAP_SEC = 0.1              # longer without a sample is missing data: three frames of the 30 Hz server
FOCUS_STOP_SEC = 0.5                  # after losing focus, the held key stops the character this soon
PITCH_MIN_DEG = 20.0                  # the look up/down in Demo changes the control pitch at least this much...
PITCH_HEADING_DEG = 1.0               # ...while the direction of movement stays within this...
PITCH_YAW_DEG = 0.5                   # ...the body's yaw within this...
PITCH_SPEED_RATIO = 0.05              # ...and the speed within this fraction of the speed just before
PITCH_BASELINE_SEC = 0.2
TURN_TOLERANCE_DEG = 5.0              # the observer sees the turn, body and drawn mesh, this exactly
# While turning, the observer's mesh trails its actor by at most this long: the movement component smooths
# rotation over 0.05 s (NetworkSimulatedSmoothRotationTime), plus up to 0.1 s between updates.
MESH_LAG_SEC = 0.15
MESH_SETTLED_DEG = 1.0                # before and after the turn the mesh faces the way it does for its owner
MOVING_CM_S = 10.0
# Remote continuity: while the actor moves at a constant speed, no frame on the observer's screen shows
# the mesh standing (slower than MOVING_CM_S) or stepping back by more than the trace's resolution.
STEP_BACK_CM = 0.1
# Aiming.
RUN_SPEED, AIM_SPEED = 600.0, 300.0   # in every direction...
SPEED_RATIO = 0.01                    # ...within this fraction
HEADING_DEG = 2.0                     # the direction of movement stays what the keys say
SLOWDOWN_SEC = (0.1, 0.25)            # from running to aiming speed: not at once, not sluggish
AIM_SETTLE_SEC = 0.4                  # speeds are judged this long after a change, plus the delay to the copy
AIM_STATE_SEC = 0.5                   # every copy has a state that is held, this long after the input
VIEW = {0: (250.0, 90.0), 1: (150.0, 70.0)}    # camera distance and field of view: normal, aiming
VIEW_SEC = 0.2                        # length of the transition, eased with a top rate 1.5 times the average
VIEW_RAY_DEG = 0.1                    # the line of sight while aiming against before, at 3, 10 and 50 m
# The drawn pose, on the owner's and the observer's screen.
POSE_SEC = 0.2                        # from the hip to the shoulder, eased like the camera
POSE_SETTLE_SEC = 0.5                 # a view or a state that is held shows in the pose this long after it changed
POSE_PITCH_DEG = 1.0                  # ...the pitch that drives the pose within this of the player's view
GUN_PITCH_DEG = 5.0                   # the rifle follows the view: hip standing and aiming (not while running)...
GUN_YAW_DEG = 10.0                    # ...and points where the body faces
HAND_IN_GUN = {"hip": (23.7, -7.0, 5.9), "aim": (23.4, -7.9, 5.4)}  # the left hand in the space of weapon_r, from Lyra's clips...
HAND_CM = 1.0                         # ...and how far from there it may be
HEAD_APART_DEG = 30.0                 # running, the head looking up is this far from the head looking down
CAMERA_PIVOT_Z, CAMERA_RIGHT, CAMERA_UP = 60.0, 60.0, 10.0     # AFinalsCharacter's camera boom


def key_events(scenario):
    """Every key event the scenario plays: (script seconds, press or release, key)."""
    if scenario in AIM_SCENARIOS:
        return AIM_SCENARIOS[scenario][0]
    if scenario not in MOVES:
        return [(FOCUS_PRESS[1], "press", FOCUS_PRESS[0])]
    events = []
    for _, keys, press, release, _ in MOVES[scenario]["segments"]:
        events += [(press, "press", k) for k in keys] + [(release, "release", k) for k in keys]
    return events


def write_script(scenario, start_unix_ms, path):
    lines = ["# %s scenario, generated by TestPlay.py" % scenario, "start %d" % start_unix_ms]
    events = [(time, "%s %s" % (command, key)) for time, command, key in key_events(scenario)]
    if scenario in MOVES:
        move = MOVES[scenario]
        start, end, degrees = move["turn"]
        events.append((start, "mouse %.1f 0 %.2f" % (degrees / DEG_PER_COUNT, end - start)))
        for start, end, counts in move["pitch"]:
            events.append((start, "mouse 0 %d %.2f" % (counts, end - start)))
        events.append((move["end"], "end"))
    elif scenario in AIM_SCENARIOS:
        if scenario == "Aim":
            events += [(start, "mouse %d 0 %.2f" % (counts, end - start)) for start, end, counts in AIM_MOUSE]
        if scenario == "AimPose":
            events += [(start, "mouse 0 %.1f %.2f" % (degrees / DEG_PER_COUNT, end - start)) for start, end, degrees in POSE_MOUSE]
        events.append((AIM_SCENARIOS[scenario][1], "end"))
    else:
        events.append((FOCUS_END, "end"))
    for time, text in sorted(events, key=lambda e: e[0]):
        lines.append("%.3f %s" % (time, text))
    with open(path, "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")


# --- Logs -------------------------------------------------------------------------------------------------
TRACE = re.compile(
    r"TRACE t=([\d.]+) world=(\w+) pawn=(\S+) player=(\S+) role=(\w+) loc=([-\d.]+),([-\d.]+),([-\d.]+) "
    r"yaw=([-\d.]+) mesh=([-\d.]+),([-\d.]+),([-\d.]+) meshyaw=([-\d.]+) vel=([-\d.]+),([-\d.]+) "
    r"speed=([-\d.]+) dir=([-\d.]+) moving=(-?\d)(?: ctrl=([-\d.]+),([-\d.]+))?")
TRACE_AIM = re.compile(
    r" aim=(\d) max=([\d.]+)(?: cam=([-\d.]+),([-\d.]+),([-\d.]+) view=([-\d.]+),([-\d.]+) fov=([\d.]+))?")
TRACE_POSE = re.compile(
    r" look=([-\d.]+) pose=([\d.]+),([\d.]+),([-\d.]+) gun=([-\d.]+),([-\d.]+) hand=([-\d.]+),([-\d.]+),([-\d.]+) head=([-\d.]+)")
INPUT = re.compile(r"INPUT t=([\d.]+) script=([-\d.]+) (\w+)(?: ([^\r\n]*))?")
MOUSE_Y = re.compile(r"Y=([-\d.]+)")
COMMAND_LINE = re.compile(r"LogInit: Command Line: ([^\r\n]*)")
EMULATION = re.compile(r"-PktEmulationProfile=(\w+)")
# Printed when the engine applies -dpcvars; it has to happen before the renderer exists.
PRECACHING_OFF = re.compile(r"Setting CommandLine Device Profile CVar: \[\[(r\.PSOPrecaching:0)\]\]")
RHI_CREATED = re.compile(r"(Creating D3D1[12] RHI|Creating new Direct3DDevice)")
CORRECTION = re.compile(r"\*\*\* Server: Error for .*? at Time=[\d.]+ is ([\d.]+)")
REPLAY = re.compile(r"(ClientUpdatePositionAfterServerUpdate Replaying)")       # LogNetPlayerMovement Verbose
POSSESSED = re.compile(r"Possessed: (\S+) \(id (-?\d+), controller (\S+), connection ([^)]*)\) -> (\S+) at (\S+)")


class Row:
    __slots__ = ("t", "player", "role", "x", "y", "z", "yaw", "mx", "my", "myaw", "vx", "vy", "speed", "dir", "moving", "pitch",
                 "ctrl_yaw", "aim", "max_speed", "cam", "view_pitch", "view_yaw", "fov",
                 "look", "aim_alpha", "relaxed", "pose_pitch", "gun_pitch", "gun_yaw", "hand_off", "head")


def read_trace(path):
    rows = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = TRACE.search(line)
            if not m:
                continue
            g = m.groups()
            r = Row()
            r.t, r.player, r.role = float(g[0]), g[3], g[4]
            r.x, r.y, r.z, r.yaw = float(g[5]), float(g[6]), float(g[7]), float(g[8])
            r.mx, r.my, r.myaw = float(g[9]), float(g[10]), float(g[12])
            r.vx, r.vy = float(g[13]), float(g[14])
            r.speed, r.dir, r.moving = float(g[15]), float(g[16]), int(g[17])
            r.pitch, r.ctrl_yaw = (float(g[18]), float(g[19])) if g[18] is not None else (None, None)
            a = TRACE_AIM.search(line, m.end())
            r.aim, r.max_speed = (int(a[1]), float(a[2])) if a else (None, None)
            r.cam = r.view_pitch = r.view_yaw = r.fov = None
            if a and a[3] is not None:
                r.cam = tuple(float(a[i]) for i in (3, 4, 5))
                r.view_pitch, r.view_yaw, r.fov = float(a[6]), float(a[7]), float(a[8])
            p = TRACE_POSE.search(line, m.end())
            r.look = r.aim_alpha = r.relaxed = r.pose_pitch = r.gun_pitch = r.gun_yaw = r.hand_off = r.head = None
            if p:
                v = [float(x) for x in p.groups()]
                r.look, r.aim_alpha, r.relaxed, r.pose_pitch, r.gun_pitch, r.gun_yaw, r.head = v[0], v[1], v[2], v[3], v[4], v[5], v[9]
                r.hand_off = math.dist(v[6:9], HAND_IN_GUN["aim" if r.aim_alpha > 0.5 else "hip"])
            rows.append(r)
    return rows


def read_lines(path, pattern):
    with open(path, encoding="utf-8", errors="replace") as f:
        return [m.groups() for m in (pattern.search(line) for line in f) if m]


def angle_diff(a, b):
    return abs((a - b + 180.0) % 360.0 - 180.0)


def dist(a, b):
    return math.hypot(a.x - b.x, a.y - b.y)


def of(rows, player):
    return [r for r in rows if r.player == player]


def at(rows, t):
    """Last row at or before t."""
    best = None
    for r in rows:
        if r.t <= t:
            best = r
        else:
            break
    return best


def within(rows, start, end):
    return [r for r in rows if start <= r.t <= end]


def ground_speed(row):
    """The movement component's own velocity. Row.speed is the animation's copy of it."""
    return math.hypot(row.vx, row.vy)


def mesh_offset(row):
    return (row.myaw - row.yaw + 180.0) % 360.0 - 180.0


def turned_by(yaws):
    """Summed frame by frame, so that a full turn counts as 360."""
    return sum((b - a + 180.0) % 360.0 - 180.0 for a, b in zip(yaws, yaws[1:]))


def missing(start, end, **streams):
    """Why the traces cannot be judged from start to end, or None. Counts the samples on both sides too."""
    problems = []
    for label, rows in streams.items():
        before, after = at(rows, start), next((r for r in rows if r.t >= end), None)
        if before is None or after is None:
            problems.append("%s: no sample %s the window" % (label, "before" if before is None else "after"))
            continue
        times = [r.t for r in rows if before.t <= r.t <= after.t]
        gap, when = max(((b - a, a) for a, b in zip(times, times[1:])), default=(0.0, start))
        if gap > MAX_SAMPLE_GAP_SEC:
            problems.append("%s: no sample for %.3f s, %.3f s into the window" % (label, gap, when - start))
    return "; ".join(problems) or None


def find_keys(scenario, inputs):
    """When each scripted key event was really played: {(script seconds, press or release): platform seconds}.

    The driver plays an event in the first frame at or after its time, so its record lies between that time
    and the next scripted key event. Keys that go together count from the last one. Without a record of
    every key the time is None. The second result says what is missing.
    """
    events = key_events(scenario)
    times = sorted({time for time, _, _ in events})
    played, problems = {}, []
    for time, command, key in events:
        until = next((t for t in times if t > time), math.inf)
        found = next((float(i[0]) for i in inputs if i[2] == command and (i[3] or "").strip() == key
                      and time - 0.001 <= float(i[1]) < until - 0.001), None)
        if found is None:
            problems.append("%s %s at %.1f s" % (command, key, time))
        so_far = played.get((time, command), found)
        played[time, command] = None if found is None or so_far is None else max(so_far, found)
    return played, problems


def check(results, name, passed, detail, measured=None, no_data=None):
    result = {"check": name, "status": "Incomplete" if no_data else "Pass" if passed else "Fail", "detail": detail, "measured": measured}
    if no_data:
        result["missing"] = no_data
    results.append(result)


def check_conditions(results, logs, actor, net_emulation, precaching_disabled):
    """What the clients really ran with, from their own logs."""
    found, problems = {}, []
    for client in ("A", "B"):
        with open(logs[client], encoding="utf-8", errors="replace") as f:
            text = f.read()
        command, off, rhi = COMMAND_LINE.search(text), PRECACHING_OFF.search(text), RHI_CREATED.search(text)
        emulation = EMULATION.search(command.group(1)) if command else None
        found[client] = {"net_emulation": emulation.group(1) if emulation else None,
                         "pso_precaching": "disabled" if off else "default", "rhi": rhi.group(1) if rhi else None}
        if found[client]["net_emulation"] != (net_emulation if client == actor else "Off"):
            problems.append("%s: network emulation" % client)
        if bool(off) != precaching_disabled:
            problems.append("%s: PSO precaching" % client)
        if off and not (rhi and off.start() < rhi.start()):
            problems.append("%s: PSO precaching was not disabled before the renderer was created" % client)
    check(results, "run_conditions", not problems,
          "both clients ran with PSO precaching %s, and only the actor with network emulation %s"
          % ("disabled" if precaching_disabled else "at its default", net_emulation), {"clients": found, "problems": problems})


def camera(row):
    """Where the view is from the character: distance back along the line of sight, then offset right and up."""
    d = [row.cam[0] - row.x, row.cam[1] - row.y, row.cam[2] - row.z - CAMERA_PIVOT_Z]
    p, y = math.radians(row.view_pitch), math.radians(row.view_yaw)
    forward = (math.cos(p) * math.cos(y), math.cos(p) * math.sin(y), math.sin(p))
    right = (-math.sin(y), math.cos(y), 0.0)
    up = (-math.sin(p) * math.cos(y), -math.sin(p) * math.sin(y), math.cos(p))
    dot = lambda v: sum(a * b for a, b in zip(d, v))
    return -dot(forward), dot(right), dot(up)


def check_pose(results, scenario, played, T, owner, observer):
    """The pose that is drawn while the aim changes: both scenarios with every kind of it."""
    changes = sorted((time, command == "press") for time, command, key in key_events(scenario) if key == AIM)
    end = AIM_SCENARIOS[scenario][1]
    for label, rows in (("owner", owner), ("observer", observer)):
        shown = [r for r in rows if r.aim_alpha is not None]
        no_data = ("a key event is not in the actor's log" if None in played.values() else None) or missing(T(0), T(end), **{label + "_pose": shown})
        w = within(shown, T(0), T(end))
        # No frame changes the pose faster than the eased transition can: its top rate is 1.5 times the average.
        jumps = [round(b.t - T(0), 3) for z, a, b in zip(w, w[1:], w[2:])
                 if abs(b.aim_alpha - a.aim_alpha) > 1.5 * 1.15 * max(b.t - a.t, a.t - z.t) / POSE_SEC + 0.01]
        turning = max((abs(b.aim_alpha - a.aim_alpha) for a, b in zip(w, w[1:])), default=None)
        wrong, aimed, held = 0, [], 0
        for i, (time, on) in enumerate(changes):
            until = T(changes[i + 1][0]) if i + 1 < len(changes) else T(end)
            since = None if no_data else played[time, "press" if on else "release"] + POSE_SETTLE_SEC + POSE_SEC
            if since is None or since >= until:
                continue
            frames = within(shown, since, until)
            held += 1
            wrong += sum(1 for r in frames if abs(r.aim_alpha - on) > 0.001) + (not frames)
            aimed += frames if on else []
        check(results, "pose_transition:%s" % label, not jumps and wrong == 0 and held > 0,
              "the pose goes between hip and shoulder in %g s without a jump, clicks included, and is there %g s after the input" % (POSE_SEC, POSE_SETTLE_SEC + POSE_SEC),
              {"jumps_at_s": jumps[:5], "largest_step": turning, "held": held, "wrong_frames": wrong}, no_data)
        check(results, "pose_hands:%s" % label, bool(aimed) and max(r.hand_off for r in aimed) <= HAND_CM,
              "while aiming, the left hand stays within %g cm of its place on the rifle" % HAND_CM,
              {"frames": len(aimed), "worst_cm": round(max((r.hand_off for r in aimed), default=math.nan), 2)}, no_data)
        still = [r for r in aimed if abs(r.look - r.pose_pitch) < 0.5]
        off = max((abs(r.gun_pitch - r.look) for r in still), default=math.nan)
        yaw = max((abs(r.gun_yaw) for r in still), default=math.nan)
        check(results, "pose_gun:%s" % label, bool(still) and off <= GUN_PITCH_DEG and yaw <= GUN_YAW_DEG,
              "while aiming, the rifle points where the view does: pitch +-%g deg, yaw from the body +-%g deg" % (GUN_PITCH_DEG, GUN_YAW_DEG),
              {"frames": len(still), "worst_pitch_deg": round(off, 2), "worst_yaw_deg": round(yaw, 2)}, no_data)


def judge_aim_pose(results, T, owner, observer):
    """The AimPose scenario: what looking up and down does to each pose, on both screens."""
    shown = {"owner": [r for r in owner if r.aim_alpha is not None], "observer": [r for r in observer if r.aim_alpha is not None]}
    heads = {}
    for since, until, degrees, aim, relaxed, name in POSE_HELD:
        measured, ok = {}, True
        for label, rows in shown.items():
            w = within(rows, T(since) + POSE_SETTLE_SEC, T(until))
            if not w:
                ok = False
                continue
            view = statistics.median(r.pitch for r in within(owner, T(since) + POSE_SETTLE_SEC, T(until)))
            pose = max(abs(r.pose_pitch - view) for r in w)
            gun, yaw, hand = max(abs(r.gun_pitch - view) for r in w), max(abs(r.gun_yaw) for r in w), max(r.hand_off for r in w)
            blends = all(abs(r.aim_alpha - aim) < 0.001 and (relaxed is None or abs(r.relaxed - relaxed) < 0.05) for r in w)
            heads[label, name] = statistics.fmean(r.head for r in w)
            ok = ok and abs(view - degrees) < 2 and pose <= POSE_PITCH_DEG and blends
            if relaxed != 1:
                ok = ok and gun <= GUN_PITCH_DEG and yaw <= GUN_YAW_DEG and hand <= HAND_CM
            measured[label] = {"view": round(view, 1), "pose_off": round(pose, 2), "gun_off": round(gun, 2), "gun_yaw": round(yaw, 2),
                               "hand_cm": round(hand, 2), "head": round(heads[label, name], 1), "right_pose": blends, "frames": len(w)}
        check(results, "pose_look:%s" % name, ok,
              "%g s after the view stops, the pose has its pitch (+-%g deg)%s" % (POSE_SETTLE_SEC, POSE_PITCH_DEG, "" if relaxed == 1 else
              ", the rifle follows it (+-%g, yaw +-%g deg) and the left hand is on it (%g cm)" % (GUN_PITCH_DEG, GUN_YAW_DEG, HAND_CM)), measured,
              missing(T(since) + POSE_SETTLE_SEC, T(until), **shown))
    apart = {label: round(heads[label, "run_up"] - heads[label, "run_down"], 1) if (label, "run_up") in heads and (label, "run_down") in heads else None for label in shown}
    check(results, "pose_run_head", all(v is not None and v >= HEAD_APART_DEG for v in apart.values()),
          "while running, the head shows up from down: at least %g deg apart" % HEAD_APART_DEG, apart, missing(T(9.5), T(13.3), **shown))
    # Past the horizon the pitch must take the short way. Angles are decoded to 0..360 on the observer.
    top = max(abs(r.pitch) for r in within(owner, T(0), T(AIM_SCENARIOS["AimPose"][1])))
    worst = {label: round(max((abs(r.pose_pitch) for r in within(rows, T(0), T(AIM_SCENARIOS["AimPose"][1]))), default=math.nan), 1) for label, rows in shown.items()}
    check(results, "pose_short_way", all(v <= top + POSE_PITCH_DEG for v in worst.values()),
          "the pose never looks further up or down than the player did", dict(worst, player=round(top, 1)), missing(T(0), T(AIM_SCENARIOS["AimPose"][1]), **shown))


def judge_aim(results, played, T, server, owner, observer, observer_own, net_emulation):
    """The Aim scenario: state, speed and camera on every copy of the actor."""
    copies = {"owner": owner, "server": server, "observer": observer}
    shift = 0.25 if net_emulation != "Off" else 0.1       # how much later a copy may be than the owner
    frame = statistics.median(b.t - a.t for a, b in zip(owner, owner[1:]))
    changes = sorted((time, command == "press") for time, command, key in AIM_SCENARIO if key == AIM)
    end = AIM_SCENARIOS["Aim"][1]
    lost = None if all(v is not None for v in played.values()) else "a key event is not in the actor's log"
    everywhere = lost or missing(T(0), T(end), **copies)
    no_aim = None if all(r.aim is not None for rows in copies.values() for r in rows) else "the trace has no aim state"
    if lost or no_aim:
        check(results, "aim", False, "the aim can be judged", None, lost or no_aim)
        return
    when = lambda time, on: played[time, "press" if on else "release"]

    # The owner does not wait for the server: its state changes in the next frame, and the speed with it.
    # The server's change that answers the owner's n-th is its n-th: with a delay longer than a click, the next
    # time the server has the same state can still be the click before. If the server missed some, only changes
    # of a state that had been held long enough for the server to have it are compared.
    server_changes = [b for a, b in zip(server, server[1:]) if a.aim != b.aim and b.t > T(0)]
    by_order = [b.aim for b in server_changes] == [on for _, on in changes]
    late, not_first, slow = [], [], []
    for i, (time, on) in enumerate(changes):
        t = when(time, on)
        before = at(owner, t)
        own = next((r.t for r in owner if r.t > t and r.aim == on), None)
        if by_order:
            confirmed = server_changes[i].t
        elif i == 0 or time - changes[i - 1][0] > AIM_STATE_SEC:
            confirmed = next((r.t for r in server if r.t > t and r.aim == on), None)
        else:
            confirmed = math.inf
        late.append(None if own is None or before.aim == on else own - t)
        not_first.append(own is None or confirmed is None or own >= confirmed)
        if on and ground_speed(before) > 590:
            slow.append(next((r.t - t for r in owner if r.t > t and ground_speed(r) < 599), None))
    ok = None not in late + slow and max(late + [0]) <= 1.5 * frame + 0.001 and max(slow + [0]) <= 2.5 * frame + 0.001 and not any(not_first)
    check(results, "aim_local_response", ok and len(slow) >= len(AIM_DIRECTIONS),
          "each press and release of the aim button changes the owner's state within a frame, before the server's, and slows a run within two",
          {"changes": len(late), "slowest_state_s": None if None in late else round(max(late), 4), "server_first": sum(not_first),
           "runs_slowed": len(slow), "slowest_speed_s": None if None in slow or not slow else round(max(slow), 4), "owner_frame_s": round(frame, 4)},
          everywhere)

    # A state that is held is the same everywhere, until the next change.
    for label, rows in copies.items():
        wrong, checked, longest = 0, 0, 0.0
        for i, (time, on) in enumerate(changes):
            until = T(changes[i + 1][0]) if i + 1 < len(changes) else T(end)
            t = when(time, on)
            if until - t <= AIM_STATE_SEC:
                continue
            held = within(rows, t + AIM_STATE_SEC, until)
            checked += 1
            wrong += sum(1 for r in held if r.aim != on) + (not held)
            longest = max(longest, next((r.t - t for r in rows if r.t > t and r.aim == on), math.inf))
        check(results, "aim_state:%s" % label, checked > 0 and wrong == 0,
              "a held state is the player's in every frame from %g s after the input to the next one" % AIM_STATE_SEC,
              {"states": checked, "wrong_frames": wrong, "longest_until_seen_s": round(longest, 3)}, everywhere)
    clicks = [sum(1 for a, b in zip(w, w[1:]) if a.aim != b.aim) for w in
              (within(rows, T(AIM_CLICKS[0]) - 0.1, T(33.4)) for rows in copies.values())]
    check(results, "aim_clicks", clicks[0] == 2 * len(AIM_CLICKS) and clicks[1] > 0,
          "quick clicks all count for the owner (the others may miss some: they see the newest state)",
          dict(zip(("owner_changes", "server_changes", "observer_changes"), clicks)), everywhere)

    # Speed and heading in every direction: running, aiming, running again.
    for name, keys, start, angle in AIM_DIRECTIONS:
        on, off = round(start + AIM_AFTER, 3), round(start + AIM_UNTIL, 3)
        begin, aim, unaim, stop = played[start, "press"], when(on, True), when(off, False), played[round(start + AIM_RUN, 3), "release"]
        measured, ok = {}, True
        for label, rows in copies.items():
            delay = 0.0 if label == "owner" else shift
            for phase, a, b, speed in (("run", begin + 0.4, aim, RUN_SPEED), ("aim", aim + AIM_SETTLE_SEC, unaim, AIM_SPEED), ("run_again", unaim + AIM_SETTLE_SEC, stop, RUN_SPEED)):
                w = within(rows, a + delay, b)
                speeds = [ground_speed(r) for r in w]
                yaw = at(owner, b).ctrl_yaw
                turn = max((angle_diff(math.degrees(math.atan2(r.vy, r.vx)), yaw + angle) for r in w), default=None)
                good = len(w) > 2 and max(abs(v - speed) for v in speeds) <= speed * SPEED_RATIO and turn <= HEADING_DEG
                ok = ok and good
                measured["%s_%s" % (label, phase)] = [round(min(speeds), 1), round(max(speeds), 1), round(turn, 2)] if w else None
        check(results, "aim_speed:%s" % name, ok, "%s: %g, %g while aiming, %g cm/s again (+-%g%%), heading +-%g deg: [slowest, fastest, off heading]"
              % ("+".join(keys), RUN_SPEED, AIM_SPEED, RUN_SPEED, 100 * SPEED_RATIO, HEADING_DEG), measured, everywhere)
        w = [r for r in owner if r.t > aim]
        took = next((r.t - aim for r in w if ground_speed(r) <= AIM_SPEED * (1 + SPEED_RATIO)), None)
        check(results, "aim_slowdown:%s" % name, took is not None and SLOWDOWN_SEC[0] <= took <= SLOWDOWN_SEC[1],
              "the owner slows from %g to %g cm/s in %g to %g s" % ((RUN_SPEED, AIM_SPEED) + SLOWDOWN_SEC), {"took_s": None if took is None else round(took, 3)}, everywhere)

    # Changing direction with the aim, and starting to run while aiming.
    sample = {}
    for name, a, b, speed, angle in (("left_then_aim_right", 35.1, 35.9, AIM_SPEED, 90.0), ("start_while_aiming", 36.6, 37.4, AIM_SPEED, 0.0)):
        w = within(server, T(a) + 0.4 + shift, T(b))
        yaw = at(owner, T(b)).ctrl_yaw
        sample[name] = ok = bool(w) and all(abs(ground_speed(r) - speed) <= speed * SPEED_RATIO and
                                            angle_diff(math.degrees(math.atan2(r.vy, r.vx)), yaw + angle) <= HEADING_DEG for r in w)
        fast = max((ground_speed(r) for r in within(owner, T(a) + 0.4, T(b))), default=None)
        sample[name + "_owner_fastest"] = None if fast is None else round(fast, 1)
    started = max((ground_speed(r) for rows in copies.values() for r in within(rows, T(36.6), T(37.4))), default=math.inf)
    check(results, "aim_combined", sample["left_then_aim_right"] and sample["start_while_aiming"] and started <= AIM_SPEED * (1 + SPEED_RATIO),
          "turning round together with the aim, and starting to run while aiming, end at %g cm/s the right way; the start never exceeds it" % AIM_SPEED,
          dict(sample, fastest_start=round(started, 1)), everywhere)

    # The camera, from what the owner really saw.
    w = [r for r in within(owner, T(0), T(end)) if r.cam]
    view = [camera(r) for r in w]
    no_view = everywhere or missing(T(0), T(end), owner_view=[r for r in owner if r.cam])
    if no_view:
        check(results, "aim_view", False, "the camera follows the aim", None, no_view)
        return
    jumps = []
    for i in range(2, len(w)):
        dt = max(w[i].t - w[i - 1].t, w[i - 1].t - w[i - 2].t) * 1.15
        part = 1.5 * dt / VIEW_SEC
        if abs(w[i].fov - w[i - 1].fov) > part * (VIEW[0][1] - VIEW[1][1]) + 0.05 or abs(view[i][0] - view[i - 1][0]) > part * (VIEW[0][0] - VIEW[1][0]) + 0.5:
            jumps.append(round(w[i].t - T(0), 3))
    wrong = 0
    for i, (time, on) in enumerate(changes):
        t, until = when(time, on), T(changes[i + 1][0]) if i + 1 < len(changes) else T(end)
        for r, v in zip(w, view):
            if t + VIEW_SEC + 3 * frame < r.t < until and (abs(v[0] - VIEW[on][0]) > 0.5 or abs(r.fov - VIEW[on][1]) > 0.05):
                wrong += 1
    side = max(math.hypot(v[1] - CAMERA_RIGHT, v[2] - CAMERA_UP) for v in view)
    off_ray = max(max(angle_diff(r.view_yaw, r.ctrl_yaw), abs(r.view_pitch - r.pitch)) for r in w)
    check(results, "aim_view", not jumps and wrong == 0,
          "the view goes from %g cm, %g deg to %g cm, %g deg and back without a jump, clicks included" % (VIEW[0] + VIEW[1]),
          {"jumps_at_s": jumps[:5], "wrong_frames_when_settled": wrong, "distance": [round(min(v[0] for v in view), 1), round(max(v[0] for v in view), 1)],
           "fov": [min(r.fov for r in w), max(r.fov for r in w)]})
    ray = {"%gm" % m: round(math.degrees(math.atan2(side, m * 100)) + off_ray, 4) for m in (3, 10, 50)}
    check(results, "aim_keeps_target", max(ray.values()) <= VIEW_RAY_DEG,
          "in every frame the line of sight is the one of the normal camera, within %g deg at 3, 10 and 50 m" % VIEW_RAY_DEG,
          {"worst_deg": ray, "camera_off_line_cm": round(side, 3), "view_off_control_deg": round(off_ray, 4)})
    first, last, _ = AIM_MOUSE[0]
    turned = angle_diff(at(owner, T(last) + 0.05).ctrl_yaw, at(owner, T(first) - 0.02).ctrl_yaw)
    during = [r.fov for r in within(owner, T(first) + 0.02, T(last))]
    check(results, "aim_mouse_during_transition", turned > 3.0 and bool(during) and VIEW[1][1] < min(during) < VIEW[0][1],
          "the mouse turns the view while the camera is still moving in", {"turned_deg": round(turned, 2), "fov_meanwhile": [round(min(during), 1), round(max(during), 1)] if during else None})
    own = [r for r in within(observer_own, T(0), T(end)) if r.cam]
    same = bool(own) and all(abs(r.fov - VIEW[0][1]) < 0.01 and abs(camera(r)[0] - VIEW[0][0]) < 0.5 for r in own)
    check(results, "aim_view_is_local", same and not any(r.aim for r in own), "the other player's own view and state do not change", {"frames": len(own)},
          missing(T(0), T(end), observer_view=[r for r in observer_own if r.cam]))


def judge_aim_focus(results, played, T, focus_times, server, owner, observer):
    copies = {"owner": owner, "server": server, "observer": observer}
    switch, back = focus_times.get("switch_platform"), focus_times.get("back_platform")
    foreground = all(focus_times.get(k) for k in ("actor_foreground_before", "observer_foreground_after", "actor_foreground_again"))
    no_data = ("no focus switch time" if switch is None or back is None else None if None not in played.values() else "a key event is not in the actor's log")
    end = T(AIM_SCENARIOS["AimFocus"][1])
    no_data = no_data or missing(T(0), end, **copies) or (
        None if all(r.aim is not None for rows in copies.values() for r in rows) else "the trace has no aim state")
    detail = "losing the focus while running and aiming ends both on every copy within %g s, with the keys still down" % AIM_STATE_SEC
    if no_data:
        check(results, "aim_focus_release", False, detail, None, no_data)
        return
    before = at(server, switch)
    ready = before.aim == 1 and abs(ground_speed(before) - AIM_SPEED) <= AIM_SPEED * SPEED_RATIO
    released = played[2.5, "release"]
    left = {}
    for label, rows in copies.items():
        w = within(rows, switch + AIM_STATE_SEC, T(3.5))
        left[label] = {"frames": len(w), "aiming": sum(1 for r in w if r.aim), "moving": sum(1 for r in w if ground_speed(r) >= MOVING_CM_S)}
    ok = foreground and all(v["frames"] > 0 and not v["aiming"] and not v["moving"] for v in left.values()) and released > switch + AIM_STATE_SEC + 0.2
    stop = next((r.t - switch for r in server if r.t >= switch and not r.aim), None)
    check(results, "aim_focus_release", ok, detail,
          {"foreground": focus_times, "server_aim_at_switch": before.aim, "server_speed_at_switch": round(ground_speed(before), 1),
           "server_aim_ended_after_s": None if stop is None else round(stop, 3), "keys_let_go_after_s": round(released - switch, 3), "after": left},
          None if ready else "the server's copy was not running and aiming when the focus went")
    ran = max((ground_speed(r) for r in within(server, played[3.5, "press"], played[3.9, "press"])), default=0.0)
    again = {}
    for label, rows in copies.items():
        w = within(rows, played[3.9, "press"] + 0.65, T(4.9))
        again[label] = {"frames": len(w), "not_aiming": sum(1 for r in w if not r.aim),
                        "wrong_speed": sum(1 for r in w if abs(ground_speed(r) - AIM_SPEED) > AIM_SPEED * SPEED_RATIO)}
    check(results, "aim_focus_return", foreground and back < T(3.5) and ran > 500
          and all(v["frames"] > 0 and not v["not_aiming"] and not v["wrong_speed"] for v in again.values()),
          "with the focus back, the keys move the character and aim again, on every copy", {"fastest_before_aiming": round(ran, 1), "copies": again})

    # What every copy has to show, from the input alone: copies that agree on a wrong state are wrong too.
    expected = [(played[0.3, "press"], switch, 1), (switch, played[3.9, "press"], 0),
                (played[3.9, "press"], played[4.9, "release"], 1), (played[4.9, "release"], end, 0)]
    wrong = {label: [sum(1 for r in w if r.aim != on) if w else "no frames"
                     for w, on in ((within(rows, since + AIM_STATE_SEC, until), on) for since, until, on in expected)]
             for label, rows in copies.items()}
    check(results, "aim_focus_state", not any(any(v) for v in wrong.values()),
          "every copy aims, stops with the focus, aims again and stops again, in every frame from %g s after each change to the next" % AIM_STATE_SEC,
          {"wrong_frames_aim_lost_again_released": wrong})


def judge(run_dir, scenario, actor, net_emulation, focus_times, precaching_disabled=False, forced_corrections=0.0):
    observer = "B" if actor == "A" else "A"
    logs = {name: "%s/%s.log" % (run_dir, name) for name in ("Server", "A", "B")}
    trace = {name: read_trace(path) for name, path in logs.items()}
    results = []
    check_conditions(results, logs, actor, net_emulation, precaching_disabled)

    # Who is who: each client's own character is its autonomous proxy.
    players = {}
    for client in ("A", "B"):
        # "-" is logged until the player state has replicated, in the first frames.
        own = {r.player for r in trace[client] if r.role == "Autonomous" and r.player != "-"}
        players[client] = own.pop() if len(own) == 1 else None
    possessed = read_lines(logs["Server"], POSSESSED)
    distinct = len({p[0] for p in possessed}) == 2 and len({p[4] for p in possessed}) == 2 and len({p[5] for p in possessed}) == 2
    sees_other = all(any(r.role == "Simulated" and r.player == players[other] for r in trace[client])
                     for client, other in (("A", "B"), ("B", "A")))
    check(results, "mapping", bool(players["A"] and players["B"] and players["A"] != players["B"] and distinct and sees_other),
          "server possessed two pawns for two controllers at two starts; each client controls one and sees the other",
          {"players": players, "possessed": [{"player": p[0], "controller": p[2], "connection": p[3], "pawn": p[4], "start": p[5]} for p in possessed]})
    if not (players["A"] and players["B"]):
        return results

    inputs = read_lines(logs[actor], INPUT)
    played, lost = find_keys(scenario, inputs)
    check(results, "input", not lost, "the actor's log says when each scripted key was pressed and released, before the next one was due",
          {"key_events": len(key_events(scenario)), "not_logged": len(lost)},
          "not in the actor's log: " + ", ".join(lost) if lost else None)
    if not inputs:
        return results
    zero = float(inputs[0][0]) - float(inputs[0][1])          # platform seconds at script second 0
    move = MOVES.get(scenario)
    end = move["end"] if move else AIM_SCENARIOS[scenario][1] if scenario in AIM_SCENARIOS else FOCUS_END
    T = lambda s: zero + s
    switch = focus_times.get("switch_platform")
    # When the last movement input really ended: the last key release, or in Focus the loss of the focus,
    # which releases the held key inside the engine and so has no INPUT line.
    if scenario == "Focus":
        last_input, last_input_is = switch, "window focus switched"
    else:
        last_input, last_input_is = played[max(t for t, command, _ in key_events(scenario) if command == "release"), "release"], "last key released"

    a_player, o_player = players[actor], players[observer]
    server_actor, server_observer = of(trace["Server"], a_player), of(trace["Server"], o_player)
    actor_own, observer_own = of(trace[actor], a_player), of(trace[observer], o_player)
    observer_sees_actor = of(trace[observer], a_player)

    # The player without input stays where the server put it, on every copy.
    for label, rows in [("server", server_observer), ("observer's own client", observer_own),
                        ("actor's client", of(trace[actor], o_player))]:
        w = within(rows, T(-1.0), T(end + SETTLE_SEC))
        moved = max((dist(r, w[0]) for r in w), default=None)
        turned = max((angle_diff(r.yaw, w[0].yaw) for r in w), default=None)
        check(results, "independent:%s" % label,
              bool(w) and moved < IDLE_POSITION_CM and turned < IDLE_YAW_DEG,
              "the observer's character moves < %.1f cm and turns < %.1f deg while only the actor plays" % (IDLE_POSITION_CM, IDLE_YAW_DEG),
              {"moved_cm": moved, "turned_deg": turned}, missing(T(-1.0), T(end + SETTLE_SEC), trace=rows))

    def not_moving(pressed, released):
        """Whether the server's copy never moved under this input (a failure), and why its stop cannot be judged."""
        before = at(server_actor, released)
        if before is None or ground_speed(before) >= MOVING_CM_S:
            return False, None
        if any(ground_speed(r) >= MOVING_CM_S for r in within(server_actor, pressed, released)):
            return False, "the server's copy had already stopped before the input ended"
        return True, None

    # Back to idle: the actor moves until the input ends; then the server stops it and the observer soon shows
    # it standing. All of it within this stop's own time: SETTLE_SEC, or until the next key is due if sooner.
    def check_idle(name, pressed, released, next_key):
        detail = ("the server stops the moving actor within %g s of the input's end and before the next movement input; the observer shows it"
                  " standing within %.1f s of that, and until that time is over" % (SETTLE_SEC, STOP_TO_IDLE_SEC))
        if released is None:
            check(results, name, False, detail, None, "the end of this movement input is not in the log")
            return
        until = min(released + SETTLE_SEC, math.inf if next_key is None else T(next_key))
        before = at(server_actor, released)
        server_stop = next((r.t for r in within(server_actor, released, until) if ground_speed(r) < MOVING_CM_S), None)
        idle = None if server_stop is None else next((r.t for r in within(observer_sees_actor, server_stop, until) if r.moving == 0), None)
        again = 0 if idle is None else sum(1 for r in within(observer_sees_actor, idle, until) if r.moving != 0)
        never_moved, unclear = not_moving(pressed, released)
        if never_moved:
            problem = "the server's copy did not move"
        elif server_stop is None:
            problem = "the server's copy did not stop"
        elif idle is None:
            problem = "the observer did not show it standing"
        elif idle - server_stop > STOP_TO_IDLE_SEC:
            problem = "the observer showed it standing too late"
        else:
            problem = "the observer showed it moving again" if again else None
        check(results, name, problem is None, detail,
              {"input_ended_script_s": round(released - zero, 3), "judged_for_s": round(until - released, 3),
               "server_speed_at_input_end": None if before is None else round(ground_speed(before), 1),
               "server_stop_after_input_s": None if server_stop is None else round(server_stop - released, 3),
               "observer_idle_after_server_s": None if idle is None else round(idle - server_stop, 3), "frames_moving_again": again,
               "problem": problem},
              missing(pressed, released, server=server_actor) or missing(released, until, server=server_actor, observer=observer_sees_actor) or unclear)

    if move:
        # Remote animation direction during each segment, from the observer's screen. The window starts
        # 0.5 s after the press (the character has reached full speed), later for the observer by the delay
        # it sees the server with, and ends with the release: nobody can have seen the stop by then.
        shift = 0.25 if net_emulation != "Off" else 0.1
        for name, keys, press, release, expected in move["segments"]:
            if expected is None:
                continue
            start, stop = T(press + 0.5), T(release)
            measured = {}
            for label, rows, begin in (("observer", observer_sees_actor, start + shift), ("actor", actor_own, start), ("server", server_actor, start)):
                w = within(rows, begin, stop)
                if w:
                    # Average angles via unit vectors, so that -179 and 179 average to 180.
                    mean = math.degrees(math.atan2(sum(math.sin(math.radians(r.dir)) for r in w), sum(math.cos(math.radians(r.dir)) for r in w)))
                    measured[label] = {"dir": round(mean, 1), "worst_deg": round(max(angle_diff(r.dir, expected) for r in w), 1),
                                       "idle_frames": sum(1 for r in w if r.moving != 1),
                                       "speed": round(statistics.median(ground_speed(r) for r in w), 1), "frames": len(w)}
            seen = measured.get("observer")
            check(results, "remote_direction:%s" % name,
                  bool(seen) and seen["worst_deg"] <= DIRECTION_TOLERANCE_DEG and seen["idle_frames"] == 0,
                  "in every frame the observer's animation moves, in direction %g +- %g deg for %s" % (expected, DIRECTION_TOLERANCE_DEG, "+".join(keys)),
                  measured, missing(start + shift, stop, observer=observer_sees_actor))

            # Continuity on the observer's screen, frame by frame along the direction the server moves in.
            sv, ob = within(server_actor, start, stop), within(observer_sees_actor, start + shift, stop)
            measured = None
            ok = False
            if len(sv) > 1 and len(ob) > 2:
                vx, vy = statistics.fmean(r.vx for r in sv), statistics.fmean(r.vy for r in sv)
                mean = math.hypot(vx, vy)
                measured = {"server_mean_speed": round(mean, 1), "problem": "the server's copy did not move"}
            if measured and mean >= MOVING_CM_S:
                ux, uy = vx / mean, vy / mean
                steps = [((b.mx - a.mx) * ux + (b.my - a.my) * uy, b.t - a.t) for a, b in zip(ob, ob[1:])]
                back = sum(1 for d, _ in steps if d < -STEP_BACK_CM)
                stalled = sum(1 for d, dt in steps if -STEP_BACK_CM <= d < MOVING_CM_S * dt)
                speeds = [d / dt for d, dt in steps]
                ok = back == 0 and stalled == 0
                measured = {"frames": len(steps), "stalled": stalled, "back": back, "speed_min": round(min(speeds), 1),
                            "speed_median": round(statistics.median(speeds), 1), "speed_max": round(max(speeds), 1)}
            check(results, "remote_continuity:%s" % name, ok,
                  "at constant speed, no frame on the observer's screen shows the actor standing (< %g cm/s) or stepping back (> %g cm)"
                  % (MOVING_CM_S, STEP_BACK_CM), measured,
                  missing(start, stop, server=server_actor) or missing(start + shift, stop, observer=observer_sees_actor))

        for stop in move["stops"]:
            pressed = next(T(press) for _, _, press, release, _ in move["segments"] if release == stop)
            check_idle("idle_after_stop:%.1f" % stop, pressed, played[stop, "release"],
                       min((time for time, _, _ in key_events(scenario) if time > stop), default=None))

        # The turn the observer sees: the actor's body, and the mesh that is drawn.
        start, stop, degrees = move["turn"]
        begin, finish = T(start - 0.2), T(stop + 0.4)
        w = within(observer_sees_actor, begin, finish)
        no_data = missing(begin, finish, observer=observer_sees_actor)
        turned = turned_by([r.yaw for r in w]) if w else None
        check(results, "remote_turn", turned is not None and abs(turned - degrees) <= TURN_TOLERANCE_DEG,
              "the observer sees the actor turn %g deg to the right (+-%g) while standing" % (degrees, TURN_TOLERANCE_DEG),
              {"turned_deg": None if turned is None else round(turned, 2)}, no_data)

        # The mesh has a fixed offset to the actor; its owner's client, which does not smooth it, is the reference.
        # A mesh that stands still or snaps at the end shows in the lag, even when the total is right.
        own = [at(actor_own, t) for t in (begin, finish)]
        measured, ok = None, False
        if w and all(own):
            turned = turned_by([r.myaw for r in w])
            settled = [angle_diff(mesh_offset(seen), mesh_offset(o)) for seen, o in zip((w[0], w[-1]), own)]
            lag = max(angle_diff(mesh_offset(r), mesh_offset(own[0])) for r in w)
            allowed = degrees / (stop - start) * MESH_LAG_SEC
            ok = abs(turned - degrees) <= TURN_TOLERANCE_DEG and max(settled) <= MESH_SETTLED_DEG and lag <= allowed
            measured = {"mesh_turned_deg": round(turned, 2), "largest_lag_deg": round(lag, 2), "allowed_lag_deg": round(allowed, 2),
                        "offset_error_before_after_deg": [round(v, 2) for v in settled], "owner_mesh_offset_deg": round(mesh_offset(own[0]), 2)}
        check(results, "remote_mesh_turn", ok,
              "the drawn mesh turns with the actor: %g deg (+-%g), never more than %g s behind, facing as on the owner's screen (+-%g) before and after"
              % (degrees, TURN_TOLERANCE_DEG, MESH_LAG_SEC, MESH_SETTLED_DEG), measured,
              no_data or missing(begin, finish, owner=actor_own))

    if move and move["pitch"]:
        # Looking up and down while walking forward: the server's copy keeps its heading, facing and speed
        # from the first vertical mouse input until the key is released.
        looks = [next((float(i[0]) for i in inputs if i[2] == "mouse" and start - 0.001 <= float(i[1]) < stop
                       and float((MOUSE_Y.search(i[3] or "") or (0, 0))[1]) != 0.0), None) for start, stop, _ in move["pitch"]]
        begin = looks[0]
        finish = next(played[release, "release"] for _, _, press, release, _ in move["segments"] if press <= move["pitch"][0][0] < release)
        measured, ok, no_data = None, False, "a vertical mouse input or the key release that ends this movement is not in the log"
        if None not in looks and finish is not None:
            no_data = missing(begin - PITCH_BASELINE_SEC, finish, server=server_actor)
            baseline, w = within(server_actor, begin - PITCH_BASELINE_SEC, begin), within(server_actor, begin, finish)
            pitches = [r.pitch for r in w if r.pitch is not None]
            if baseline and len(w) > 1 and pitches:
                base = statistics.median(ground_speed(r) for r in baseline)
                speeds = [ground_speed(r) for r in baseline + w]
                # The distance covered, in case the velocity is kept while the character does not follow it.
                covered = dist(w[0], w[-1]) / (w[-1].t - w[0].t)
                headings = [math.degrees(math.atan2(r.vy, r.vx)) for r in w]
                heading_spread = max(angle_diff(h, headings[0]) for h in headings)
                yaw_spread = max(angle_diff(r.yaw, w[0].yaw) for r in w)
                pitch_range = max(pitches) - min(pitches)
                allowed = base * PITCH_SPEED_RATIO
                ok = (base > MOVING_CM_S and max(abs(v - base) for v in speeds + [covered]) <= allowed
                      and pitch_range >= PITCH_MIN_DEG and heading_spread <= PITCH_HEADING_DEG and yaw_spread <= PITCH_YAW_DEG)
                measured = {"control_pitch_range_deg": round(pitch_range, 2), "heading_spread_deg": round(heading_spread, 3),
                            "yaw_spread_deg": round(yaw_spread, 3), "speed_before": round(base, 1), "speed_min": round(min(speeds), 1),
                            "speed_max": round(max(speeds), 1), "speed_from_distance": round(covered, 1), "frames": len(w)}
        check(results, "pitch_keeps_ground_movement", ok,
              "looking up and down (>= %g deg of control pitch) while walking forward changes neither the heading (<= %g) nor the body yaw (<= %g) nor the speed (<= %g%%)"
              % (PITCH_MIN_DEG, PITCH_HEADING_DEG, PITCH_YAW_DEG, 100 * PITCH_SPEED_RATIO), measured, no_data)

    if scenario == "Focus":
        foreground_ok = all(focus_times.get(k) for k in ("actor_foreground_before", "observer_foreground_after", "observer_foreground_at_end"))
        stop = drift = speed = unclear = None
        if switch is not None:
            stop = next((r.t for r in server_actor if r.t >= switch and ground_speed(r) < MOVING_CM_S), None)
            later = [r for r in server_actor if switch + FOCUS_STOP_SEC <= r.t <= T(FOCUS_END)]
            drift = max(dist(r, later[0]) for r in later) if later else None
            before = at(server_actor, switch)
            speed = None if before is None else round(ground_speed(before), 1)
            _, unclear = not_moving(T(FOCUS_PRESS[1]), switch)
        moving_before = speed is not None and speed > 300
        delay = None if (stop is None or switch is None) else stop - switch
        check(results, "focus_release", bool(foreground_ok) and moving_before and delay is not None and delay <= FOCUS_STOP_SEC
              and drift is not None and drift < IDLE_POSITION_CM,
              "while W is held, losing the window focus stops the character within %.1f s and it stays stopped" % FOCUS_STOP_SEC,
              {"foreground": focus_times, "server_speed_at_switch": speed,
               "stop_after_switch_s": None if delay is None else round(delay, 3), "drift_after_stop_cm": drift},
              "no focus switch time" if switch is None else missing(switch, T(FOCUS_END), server=server_actor) or unclear)
        check_idle("idle_after_focus_loss", T(FOCUS_PRESS[1]), switch, None)

    if scenario == "Aim":
        judge_aim(results, played, T, server_actor, actor_own, observer_sees_actor, observer_own, net_emulation)
        check_pose(results, scenario, played, T, actor_own, observer_sees_actor)
    elif scenario == "AimPose":
        judge_aim_pose(results, T, actor_own, observer_sees_actor)
        check_pose(results, scenario, played, T, actor_own, observer_sees_actor)
    elif scenario == "AimFocus":
        judge_aim_focus(results, played, T, focus_times, server_actor, actor_own, observer_sees_actor)

    # Everyone agrees one second after the last movement input ended, and still does when the run is over.
    def check_agreement(name, reference, reference_is, t):
        streams = {"server": server_actor, "actor": actor_own, "observer": observer_sees_actor}
        samples = {label: at(rows, t) for label, rows in streams.items()}
        s, a, o = samples["server"], samples["actor"], samples["observer"]
        measured, ok = None, False
        if s and a and o:
            pos = max(dist(s, a), dist(s, o))
            mesh = math.hypot(o.mx - s.mx, o.my - s.my)
            yaw = max(angle_diff(s.yaw, a.yaw), angle_diff(s.yaw, o.yaw), angle_diff(s.myaw, o.myaw))
            ok = pos < FINAL_POSITION_CM and mesh < FINAL_POSITION_CM and yaw < FINAL_YAW_DEG and s.aim == a.aim == o.aim and not s.aim
            measured = {"reference": reference_is, "reference_script_s": round(reference - zero, 3), "compared_script_s": round(t - zero, 3),
                        "sample_age_s": {label: round(t - r.t, 4) for label, r in samples.items()},
                        "position_cm": round(pos, 2), "observer_mesh_cm": round(mesh, 2), "yaw_deg": round(yaw, 3),
                        "server": [round(s.x, 1), round(s.y, 1), round(s.yaw, 2)]}
            if s.aim is not None:
                measured["aim"] = {label: r.aim for label, r in samples.items()}
        check(results, name, ok, "%.0f s after the reference, server, actor and observer agree within %.0f cm and %.0f deg (mesh included), and none aims"
              % (SETTLE_SEC, FINAL_POSITION_CM, FINAL_YAW_DEG), measured, missing(t, t, **streams))

    if last_input is None:
        check(results, "final_state", False, "server, actor and observer agree after the last input", None, "no end of the last movement input")
    else:
        check_agreement("final_state", last_input, last_input_is, last_input + SETTLE_SEC)
    check_agreement("final_state_at_end", T(end), "end of the input script", T(end + SETTLE_SEC))

    # Local response: the actor's own client moves before the server has seen the input.
    first_press = played[next(t for t, _, key in key_events(scenario) if key != AIM), "press"]
    if first_press is None:
        check(results, "local_response", False, "the actor's client moves within one frame of the key press", None, "the first key press is not in the log")
    else:
        def first_move(rows):
            base = at(rows, first_press)
            # Any movement counts: accelerating from rest, the first frame covers well under 1 cm (0.6 cm
            # at 90 fps), and the trace logs positions to 0.1 cm.
            return None if base is None else next((r.t for r in rows if r.t > first_press and dist(r, base) >= 0.1), None)
        own_frames = sorted({r.t for r in trace[actor]})
        frame = statistics.median(b - a for a, b in zip(own_frames, own_frames[1:]))
        c, sv, ob = first_move(actor_own), first_move(server_actor), first_move(observer_sees_actor)
        ok = c is not None and sv is not None and c - first_press <= frame * 1.5 + 0.001 and c < sv
        check(results, "local_response", ok,
              "the actor's client moves within one frame of the key press, before the server's copy moves",
              {"actor_client_s": None if c is None else round(c - first_press, 4), "server_s": None if sv is None else round(sv - first_press, 4),
               "observer_s": None if ob is None else round(ob - first_press, 4), "actor_frame_s": round(frame, 4)},
              missing(first_press, sv or first_press, server=server_actor) or missing(first_press, c or first_press, actor=actor_own))

    # Informational: movement corrections the server sent (p.NetShowCorrections on the server).
    # Their time is that of the trace line before them.
    errors, t = [], None
    with open(logs["Server"], encoding="utf-8", errors="replace") as f:
        for line in f:
            trace_line, error = TRACE.search(line), CORRECTION.search(line)
            if trace_line:
                t = float(trace_line[1])
            elif error:
                errors.append((t, float(error[1])))
    measured = {"count": len(errors), "largest_cm": max((e for _, e in errors), default=None),
                "at_script_s": [None if t is None else round(t - zero, 2) for t, _ in errors[:20]]}
    if scenario in AIM_SCENARIOS and not forced_corrections:
        late = sum(1 for t, _ in errors if last_input is not None and t is not None and t > last_input + SETTLE_SEC)
        check(results, "corrections", late == 0 and (net_emulation != "Off" or not errors),
              "the server corrects nothing without network emulation, and with it nothing more from %g s after the last input" % SETTLE_SEC, measured)
    else:
        results.append({"check": "corrections", "status": "Info", "detail": "position errors the server corrected during the whole run", "measured": measured})
    if forced_corrections:
        replays = len(read_lines(logs[actor], REPLAY))
        check(results, "replayed", replays > 100, "the actor's client replayed moves after forced corrections", {"replays": replays})

    # Informational: how smooth the actor looks on the observer's screen, and frame rates.
    moving = [r for r in observer_sees_actor if T(0) <= r.t <= T(end)]
    steps = [math.hypot(b.mx - a.mx, b.my - a.my) / max(b.t - a.t, 1e-6) for a, b in zip(moving, moving[1:])]
    rates = {}
    for name, rows in trace.items():
        frames = sorted({r.t for r in rows if T(0) <= r.t <= T(end)})
        if len(frames) > 2:
            dts = [b - a for a, b in zip(frames, frames[1:])]
            rates[name] = {"median_ms": round(1000 * statistics.median(dts), 1), "max_ms": round(1000 * max(dts), 1)}
    results.append({"check": "info", "status": "Info", "detail": "frame times and the fastest apparent speed of the actor's mesh on the observer's screen",
                    "measured": {"frames": rates, "observer_mesh_peak_speed_cm_s": round(max(steps), 1) if steps else None}})
    return results


def main():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="command", required=True)
    s = sub.add_parser("script")
    s.add_argument("--scenario", choices=SCENARIOS, required=True)
    s.add_argument("--start-unix-ms", type=int, required=True)
    s.add_argument("--out", required=True)
    j = sub.add_parser("judge")
    j.add_argument("--dir", required=True)
    j.add_argument("--scenario", choices=SCENARIOS, required=True)
    j.add_argument("--actor", choices=["A", "B"], required=True)
    j.add_argument("--net-emulation", default="Off")
    j.add_argument("--focus-file", default="", help="JSON written by TestPlay.ps1 for the Focus scenario")
    j.add_argument("--pso-precaching-disabled", action="store_true", help="the clients were started with -DisablePsoPrecaching")
    j.add_argument("--forced-corrections", type=float, default=0.0, help="share of moves the server was told to correct")
    args = parser.parse_args()

    if args.command == "script":
        write_script(args.scenario, args.start_unix_ms, args.out)
        return 0

    focus = {}
    if args.focus_file:
        try:
            with open(args.focus_file, encoding="utf-8-sig") as f:
                focus = json.load(f) or {}
        except FileNotFoundError:
            pass
    results = judge(args.dir, args.scenario, args.actor, args.net_emulation, focus, args.pso_precaching_disabled, args.forced_corrections)
    with open("%s/Judgment.json" % args.dir, "w", encoding="utf-8") as f:
        json.dump(results, f, indent=1)
    statuses = {r["status"] for r in results}
    for r in results:
        print("[%s] %s: %s\n    %s" % (r["status"].upper(), r["check"], r["detail"], json.dumps(r["measured"])))
        if "missing" in r:
            print("    missing: %s" % r["missing"])
    outcome, code = ("FAIL", 1) if "Fail" in statuses else ("INCOMPLETE", 2) if "Incomplete" in statuses else ("PASS", 0)
    print("Result: %s" % outcome)
    return code


if __name__ == "__main__":
    sys.exit(main())
