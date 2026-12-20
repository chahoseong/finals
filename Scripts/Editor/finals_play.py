"""What a scenario uses to set up, play and observe a multiplayer session inside the editor.

Scripts/Editor.ps1 run <scenario.py> gives the scenario an instance called 'play'. Players are named A, B, ... in the
order of their clients. A player's character exists once in every world ('server', 'A', 'B', ...): 'A' in world 'A' is
the copy A controls, 'A' in world 'B' is what B sees of A. Actor names do not tell them apart: they differ per world.

Everything here raises PlayError when it could not do or record what it was asked to. None of it judges the game.
All times are the t of the movement trace (FPlatformTime::Seconds).
"""
import asyncio
import base64
import contextvars
import csv
import os
import re
import shutil
import time

import unreal

CAPTURE = "SceneCaptureToolset.SceneCaptureToolset."
EDITOR = "EditorToolset.EditorAppToolset."
TITLE_BAR = 32  # Part of the window size that the picture does not get.
PLATFORM_TIME_OFFSET = 16777216.0  # FPlatformTime::Seconds adds this to the counter time.perf_counter reads.
OVERDUE = 5.0  # Seconds that what a scenario left running gets to end before its session is closed.

# The run a task belongs to. Tasks inherit it, so it finds the ones a scenario started, and no others.
_run = contextvars.ContextVar("finals_play_run", default=None)


class PlayError(RuntimeError):
    pass


def now():
    return time.perf_counter() + PLATFORM_TIME_OFFSET


class Play:
    current = None

    def __init__(self, call_tool, out, log):
        self.tool, self.out, self.log = call_tool, out, log
        self.worlds, self.names, self.events = {}, {}, []
        self._recording, self._tracing, self._calls = None, False, set()
        self._frames = []
        self._callbacks = [unreal.register_slate_post_tick_callback(lambda _: self._frames.append(time.perf_counter()))]
        Play.current = self
        _run.set(self)

    async def _call(self, name, *, then=None, **arguments):
        """Calls an engine tool and does not return before the engine is done with it, even when canceled.

        Canceling a task does not reach the engine: it would go on holding a key, for example. 'then' gets the
        answer, also when the caller no longer does.
        """
        call = asyncio.ensure_future(self.tool(name, **arguments))
        self._calls.add(call)
        call.add_done_callback(self._calls.discard)
        if then:
            call.add_done_callback(lambda done: None if done.cancelled() or done.exception() else then(done.result()))
        try:
            return await asyncio.shield(call)
        except asyncio.CancelledError:
            await asyncio.wait([call])
            raise

    # --- Session -------------------------------------------------------------------------------------

    async def start(self, clients=2, size=(1280, 720), server_fps=30, client_fps=0, timeout=30.0):
        """Starts a dedicated server and clients in the open map, and waits until every world has every character.

        A session that is still running is stopped first, so each start is a fresh one. server_fps 30 matches the
        packaged server; 0 ticks a world with every editor frame. Returns the seconds it took.
        """
        began = time.perf_counter()
        await self.stop()
        settings = unreal.get_default_object(unreal.LevelEditorPlaySettings)
        values = {"PlayNumberOfClients": clients, "ServerFixedFPS": server_fps,
                  "ClientFixedFPS": [client_fps] if client_fps else [],
                  "NewWindowWidth": size[0], "NewWindowHeight": size[1] + TITLE_BAR,
                  "ClientWindowWidth": size[0], "ClientWindowHeight": size[1] + TITLE_BAR}
        for name, value in values.items():
            settings.set_editor_property(name, value)
        # Without this the windows keep the size the editor started with.
        unreal.SystemLibrary.execute_console_command(None, "r.SetRes %dx%dw" % (size[0], size[1] + TITLE_BAR))
        await self.tool(EDITOR + "StartPIE", options={"playMode": "PlayMode_InEditorFloating"})

        labels = [chr(ord("A") + i) for i in range(clients)]
        while True:
            problem = await self._find_players(labels)
            if not problem:
                break
            if time.perf_counter() - began > timeout:
                raise PlayError("the session is not ready after %g s: %s" % (timeout, problem))
            await asyncio.sleep(0.05)
        self.mark("session ready")
        return time.perf_counter() - began

    async def _find_players(self, labels):
        """Fills worlds and names. Returns what is still missing, or None."""
        found = {w["pIEInstance"]: w["world"]["refPath"]
                 for w in await self.tool(CAPTURE + "ListWorlds") if w["worldType"] == "PIE"}
        if len(found) != len(labels) + 1:
            return "%d of %d worlds" % (len(found), len(labels) + 1)
        paths = [found[i] for i in sorted(found)]
        self.worlds = dict(zip(["server"] + labels, (unreal.load_object(None, path) for path in paths)))
        self.names = {}
        for label in labels:
            controller = self.controller(label)
            state = controller.get_editor_property("player_state") if controller else None
            if not state or not state.get_player_name():
                return "player %s has not joined" % label
            self.names[label] = str(state.get_player_name())
        if len(set(self.names.values())) != len(labels):
            return "the players' names are not unique"
        for world in self.worlds:
            for label in labels:
                if not self._pawn(label, world):
                    return "world %s has no character of %s" % (world, label)
        return None

    async def stop(self):
        """Ends the session, if one runs."""
        if await self.tool(EDITOR + "IsPIERunning"):
            await self.tool(EDITOR + "StopPIE")
        self.worlds, self.names = {}, {}

    async def finish(self):
        """Called after every scenario: stops what it left running and writes the events. The session stays.

        Returns how smoothly the editor ran. A slow editor has too few frames to show what a scenario looks for.
        Raises PlayError when the scenario had not waited for something it started.
        """
        Play.current = None
        try:
            problem = await self._end_tasks()
        except Exception as error:  # The rest still has to be cleaned up.
            problem = "cannot end what the scenario left running: %s" % error
        for handle in self._callbacks:
            unreal.unregister_slate_post_tick_callback(handle)
        self._callbacks = []
        if self._tracing:
            self._trace_on(False)
        try:
            if self._recording:
                await self.stop_recording()
        finally:
            if self.events:
                self._write("events.csv", self.events)
        if problem:
            raise PlayError(problem)
        frames = sorted(b - a for a, b in zip(self._frames, self._frames[1:])) or [0.0]
        return {"frames": len(self._frames), "median_ms": round(frames[len(frames) // 2] * 1000, 1),
                "slowest_ms": [round(frame * 1000) for frame in frames[:-4:-1]]}

    async def _end_tasks(self):
        """Ends what the scenario left running, so that none of it acts on the next one. Returns what was wrong."""
        left = {task for task in asyncio.all_tasks() if task.get_context().get(_run) is self}
        if not left:
            return None
        for task in left - self._calls:  # The calls end by themselves, see _call.
            task.cancel()
        problem = "the scenario ended while %d of its actions were still running" % len(left - self._calls or left)
        _, overdue = await asyncio.wait(left, timeout=OVERDUE)
        if overdue:
            # The engine cannot release a key early, but it does when its world goes.
            await self.stop()
            problem += "; the session was closed to end them"
            _, overdue = await asyncio.wait(overdue, timeout=OVERDUE)
        if overdue:
            problem += ", and %d did not end: restart the editor" % len(overdue)
        return problem

    # --- Looking at the game -------------------------------------------------------------------------

    def _pawn(self, player, world):
        for pawn in unreal.GameplayStatics.get_all_actors_of_class(self.worlds[world], unreal.Character):
            state = pawn.get_editor_property("player_state")
            if state and str(state.get_player_name()) == self.names[player]:
                return pawn
        return None

    def pawn(self, player, world=None):
        """The character of a player as it exists in a world; without a world, the copy the player controls."""
        world = world or player
        pawn = self._pawn(player, world) if player in self.names and world in self.worlds else None
        if not pawn:
            raise PlayError("world %s has no character of player %s" % (world, player))
        return pawn

    def controller(self, player):
        return unreal.GameplayStatics.get_player_controller(self.worlds[player], 0)

    def mark(self, text):
        """Notes a moment in events.csv, to find it again in the trace and the video."""
        self.events.append({"t": round(now(), 4), "event": text})

    async def wait(self, seconds, world="A"):
        """Waits in the time of a game world. Unlike a wall clock it does not run on through a stall of the editor."""
        world = self.worlds[world]
        end = unreal.GameplayStatics.get_time_seconds(world) + seconds
        while unreal.GameplayStatics.get_time_seconds(world) < end:
            await asyncio.sleep(0)

    def console(self, world, command):
        unreal.SystemLibrary.execute_console_command(self.worlds[world], command)

    # --- Acting --------------------------------------------------------------------------------------

    async def hold(self, player, *keys, seconds):
        """Holds keys (FKey names, such as W or RightMouseButton) for one player and returns after the release.

        The keys go to that player's input directly, past the window, so no window needs the focus. Run it beside
        something else with play.together(...).
        """
        await self._input(player, [(key, 1.0) for key in keys], seconds)

    async def mouse(self, player, dx, dy=0.0, seconds=0.0):
        """Moves one player's mouse by dx, dy counts (dy > 0 is up), spread over seconds."""
        began, sent = time.perf_counter(), 0.0
        self.mark("%s mouse %g,%g" % (player, dx, dy))
        while sent < 1.0:
            part = min(1.0, (time.perf_counter() - began) / seconds) if seconds else 1.0
            axes = [(key, total * (part - sent)) for key, total in (("MouseX", dx), ("MouseY", dy)) if total * (part - sent)]
            sent = part
            if axes:
                await self._input(player, axes, 0.0, note=False)
            else:
                await asyncio.sleep(0)

    async def _input(self, player, values, seconds, note=True):
        if player not in self.names:
            raise PlayError("no player %s in this session" % player)
        keys = "+".join(key for key, _ in values)
        if note:
            self.mark("%s down %s" % (player, keys))
        try:
            result = await self._call("InputToolset.InputToolset.ApplyInput", request={
                "world": self.worlds[player], "durationSeconds": seconds,
                "entries": [{"key": {"keyName": key}, "value": {"x": value, "y": 0, "z": 0}} for key, value in values]})
        finally:
            if note:
                self.mark("%s up %s" % (player, keys))
        if len(result["entries"]) != len(values):  # The engine promises one result per key, in the same order.
            raise PlayError("the engine answered for %d of the %d keys %s of player %s"
                            % (len(result["entries"]), len(values), keys, player))
        for (key, _), entry in zip(values, result["entries"]):
            if not entry["bHasHandler"] or entry["heldTicks"] < 1:
                raise PlayError("the game did not take %s of player %s: %s" % (key, player, dict(entry)))

    async def together(self, *actions):
        """Runs several actions at the same time. If one fails, the others are ended before this does too.

        A key that is held then stays down for its time, as the engine cannot release it early.
        """
        tasks = [asyncio.ensure_future(action) for action in actions]
        try:
            return await asyncio.gather(*tasks)
        except BaseException:
            for task in tasks:
                task.cancel()
            await asyncio.wait(tasks)
            raise

    async def place(self, player, x, y, z=None, yaw=None):
        """Puts a player somewhere, on the server, to set up a situation.

        This is a teleport and not something the player did: the owner is corrected right after it. Do it before
        measuring, never during.
        """
        pawn = self.pawn(player, "server")
        at = unreal.Vector(x, y, pawn.get_actor_location().z if z is None else z)
        if not pawn.teleport(at, pawn.get_actor_rotation()):
            raise PlayError("player %s does not fit at %s" % (player, at.to_tuple()))
        if yaw is not None:
            self.controller(player).set_control_rotation(unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw))
        self.mark("%s placed" % player)
        await self.wait(0.5)
        if (self.pawn(player).get_actor_location() - pawn.get_actor_location()).length() > 5.0:
            raise PlayError("player %s's own client did not follow to %s" % (player, at.to_tuple()))

    def network(self, player, profile):
        """Emulates a connection for one client: Good, Average or Bad from DefaultEngine.ini, or None to end it."""
        self.console(player, "NetEmulation.PktEmulationProfile " + profile if profile else "NetEmulation.Off")
        self.mark("%s network %s" % (player, profile))

    # --- Recording -----------------------------------------------------------------------------------

    def path(self, name):
        """A file in the results of this run."""
        path = os.path.join(self.out, name)
        if os.path.exists(path):
            raise PlayError("%s exists already" % name)
        return path

    def _write(self, name, rows):
        columns = list(dict.fromkeys(key for row in rows for key in row))
        with open(self.path(name), "w", newline="", encoding="utf-8") as f:
            writer = csv.DictWriter(f, columns)
            writer.writeheader()
            writer.writerows(rows)

    async def screenshot(self, player, name):
        """Saves what a player sees now as <name>.png."""
        path = self.path(name + ".png")
        shot = await self.tool(CAPTURE + "CaptureGameViewport", world=self.worlds[player], maxResolution=1920)
        data = base64.b64decode(shot["image"]["data"])
        if not data:
            raise PlayError("the picture of %s's screen is empty" % player)
        self.mark("%s screenshot %s" % (player, name))
        with open(path, "wb") as f:
            f.write(data)

    async def start_recording(self, player, name, fps=30, limit=120.0):
        """Films what a player sees until stop_recording, as <name>.mp4. The engine films one screen at a time."""
        if self._recording:
            raise PlayError("%s is being recorded already" % self._recording[1])
        self.path(name + ".mp4")

        def started(status):
            self._recording = (status["recordingId"], name)
        await self._call(CAPTURE + "StartViewportRecording", then=started, options={
            "source": "GameViewport", "world": self.worlds[player], "frameRate": fps, "maxResolution": 1920,
            "maxDurationSeconds": limit})
        self.mark("recording %s starts" % name)

    async def stop_recording(self):
        if not self._recording:
            raise PlayError("nothing is being recorded")
        identifier, name = self._recording
        self._recording = None
        video = await self._call(CAPTURE + "StopViewportRecording", recordingId=identifier)
        self.mark("recording %s ends" % name)
        if video["frameCount"]:
            shutil.copy(video["filesystemPath"], self.path(name + ".mp4"))  # The engine deletes old recordings.
        if not video["frameCount"] or video["stopReason"] != "Requested":
            raise PlayError("recording %s is not complete: %d frames, ended by %s"
                            % (name, video["frameCount"], video["stopReason"]))
        return {"frames": video["frameCount"], "dropped": video["droppedFrameCount"],
                "seconds": video["durationSeconds"], "fps": video["achievedFrameRate"]}

    def _trace_on(self, on):
        self._tracing = on
        unreal.SystemLibrary.execute_console_command(None, "Finals.Trace.Movement %d" % on)

    def trace(self, name="trace"):
        """async with play.trace() as rows: ... records every character in every world, once per tick of that world.

        Afterwards rows holds dictionaries and <name>.csv the same: t, world, player, role, and the fields that
        FinalsMovementTrace.cpp explains. Fields with several numbers become loc_0, loc_1, ...
        """
        return _Trace(self, name)

    def sample(self, name="samples", **functions):
        """async with play.sample(height=lambda: ...) as rows: ... calls functions after every editor frame.

        For anything the trace does not have. All of them see the same moment.
        """
        return _Sample(self, name, functions)


class _Trace:
    def __init__(self, play, name):
        self.play, self.name, self.rows = play, name, []

    async def __aenter__(self):
        if self.play._tracing:
            raise PlayError("the trace is running already")
        unreal.log_flush()
        self.offset = os.path.getsize(self.play.log)
        self.play._trace_on(True)
        return self.rows

    async def __aexit__(self, kind, error, traceback):
        self.play._trace_on(False)
        text = await self._read_log()
        worlds = {re.search(r"UEDPIE_(\d+)_", w.get_path_name()).group(1): label for label, w in self.play.worlds.items()}
        players = {name: label for label, name in self.play.names.items()}
        for line in re.findall(r"LogFinalsTrace: TRACE (.*)", text):
            row = self._parse(line)
            row["world"] = worlds.get("%d" % row.pop("pie", -1))
            row["player"] = players.get(str(row["player"]))
            if not row["world"] or not row["player"]:
                raise PlayError("a trace line belongs to no known world and player: " + line)
            self.rows.append(row)
        if self.rows:
            self.play._write(self.name + ".csv", self.rows)
        seen = {(row["world"], row["player"]) for row in self.rows}
        missing = [(w, p) for w in self.play.worlds for p in self.play.names if (w, p) not in seen]
        if missing and not error:
            raise PlayError("the trace has nothing of (world, player) %s" % missing)

    async def _read_log(self):
        # The log is written by another thread: wait for a line of our own before reading it.
        end = "end of trace %s %r" % (self.name, time.perf_counter())
        unreal.log(end)
        for _ in range(200):
            unreal.log_flush()
            with open(self.play.log, encoding="utf-8", errors="replace") as f:
                f.seek(self.offset)
                text = f.read()
            if end in text:
                return text
            await asyncio.sleep(0.05)
        raise PlayError("the trace did not reach the log")

    @staticmethod
    def _parse(line):
        row = {}
        for key, value in re.findall(r"(\w+)=(\S+)", line):
            parts = value.split(",")
            for index, part in enumerate(parts):
                try:
                    part = float(part)
                except ValueError:
                    pass
                row[key if len(parts) == 1 else "%s_%d" % (key, index)] = part
        return row


class _Sample:
    def __init__(self, play, name, functions):
        self.play, self.name, self.functions, self.rows, self.error = play, name, functions, [], None

    async def __aenter__(self):
        def tick(_):
            if self.error:
                return
            try:
                self.rows.append({"t": round(now(), 4), **{key: function() for key, function in self.functions.items()}})
            except Exception as error:  # The engine would only log it.
                self.error = error
        self.handle = unreal.register_slate_post_tick_callback(tick)
        self.play._callbacks.append(self.handle)
        return self.rows

    async def __aexit__(self, kind, error, traceback):
        self.play._callbacks.remove(self.handle)
        unreal.unregister_slate_post_tick_callback(self.handle)
        if self.rows:
            self.play._write(self.name + ".csv", self.rows)
        if not error and (self.error or not self.rows):
            raise PlayError("sampling %s failed: %r" % (self.name, self.error or "no frames"))
