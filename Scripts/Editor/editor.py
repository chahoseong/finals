"""Starts, uses and closes an off-screen editor for this project. Called by Scripts/Editor.ps1, which explains the commands.

The editor is driven through the engine's own MCP server (an experimental plugin). It runs only in an editor
started here, listens on this machine only and executes any Python it is sent.
"""
import argparse
import datetime
import json
import re
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

PLUGINS = "EditorToolset,InputToolset,SceneCaptureToolset,LiveCodingToolset"
PYTHON_TOOLS = "editor_toolset.toolsets.python_scripting.PythonScriptingTools"
NO_WINDOW = 0x08000000

# The editor rewrites its settings file, play settings included, so it gets its own instead of the user's.
SETTINGS = """[/Script/UnrealEd.LevelEditorPlaySettings]
PlayNetMode=PIE_Client
PlayNumberOfClients=2
RunUnderOneProcess=True
CenterNewWindow=True
"""


class Failure(Exception):
    pass


class Editor:
    def __init__(self, args):
        self.engine = Path(args.engine) / "Engine"
        self.project = Path(args.project)
        self.root = self.project.parent
        self.timeout = args.timeout
        self.home = self.root / "Saved" / "AgentEditor"
        self.state_file = self.home / "session.json"
        sys.path.insert(0, str(self.engine / "Extras" / "AgentTools" / "mcp"))

    # --- The process ---------------------------------------------------------------------------------

    @staticmethod
    def processes():
        """Every running editor as (pid, creation time, command line)."""
        query = ("Get-CimInstance Win32_Process -Filter \"Name like 'UnrealEditor%'\" | "
                 "ForEach-Object { '{0}|{1}|{2}' -f $_.ProcessId, $_.CreationDate.ToFileTimeUtc(), $_.CommandLine }")
        out = subprocess.run(["powershell", "-NoProfile", "-Command", query], capture_output=True, text=True,
                             errors="replace", creationflags=NO_WINDOW)
        if out.returncode:
            raise Failure("cannot list processes: " + out.stderr.strip())
        rows = [line.split("|", 2) for line in out.stdout.splitlines() if line.count("|") >= 2]
        return [(int(pid), created, command) for pid, created, command in rows]

    def session(self):
        """The running editor that start opened, or None. The creation time guards against a reused process id."""
        if not self.state_file.exists():
            return None
        state = json.loads(self.state_file.read_text(encoding="utf-8"))
        alive = any(pid == state["pid"] and created == state["created"] for pid, created, _ in self.processes())
        return state if alive else None

    def need_session(self):
        state = self.session()
        if not state:
            raise Failure("no editor is running; use 'start' first")
        return state

    def save(self, state):
        self.state_file.write_text(json.dumps(state, indent=1), encoding="utf-8")

    def start(self):
        if self.session():
            raise Failure("the editor is already running")
        if any(self.project.name.lower() in command.lower() for _, _, command in self.processes()):
            raise Failure("another Unreal Editor has this project open. Two editors would fight over its assets and "
                          "binaries, so ask for it to be closed; do not close it yourself")
        run = self.home / datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        run.mkdir(parents=True)
        settings = run / "EditorPerProjectUserSettings.ini"
        settings.write_text(SETTINGS, encoding="utf-8")
        log = run / "Editor.log"
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]

        began = time.time()
        process = subprocess.Popen([
            str(self.engine / "Binaries" / "Win64" / "UnrealEditor.exe"), str(self.project), "-AgentMode",
            "-ModelContextProtocolStartServer", "-ModelContextProtocolPort=%d" % port, "-EnablePlugins=" + PLUGINS,
            "-EditorPerProjectUserSettingsINI=" + settings.as_posix(), "-abslog=" + log.as_posix()],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        created = next((c for pid, c, _ in self.processes() if pid == process.pid), None)
        if created is None:  # Without it, stop would not recognize the editor later.
            process.kill()
            raise Failure("the editor was not in the list of processes after it was started, and was closed again; see %s" % log)
        state = {"pid": process.pid, "created": created, "port": port, "log": str(log)}
        self.save(state)
        while time.time() - began < self.timeout:
            if process.poll() is not None:
                raise Failure("the editor exited with code %s while starting; see %s" % (process.returncode, log))
            if self.ready(state):
                print("Editor ready in %.1f s (pid %d). Log: %s" % (time.time() - began, process.pid, log))
                self.warn_stale(self.stale(state))
                return
            time.sleep(0.5)
        raise Failure("the editor did not answer within %d s; see %s, then use 'stop'" % (self.timeout, log))

    def stop(self):
        state = self.session()
        if not state:
            print("No editor to stop.")
            return
        began = time.time()
        try:
            self.python(state, "unreal.SystemLibrary.quit_editor()", timeout=20)
        except (Failure, OSError):
            pass  # The connection can close before the answer; whether the process ends is what counts.
        if self.wait_for_end(60):
            print("Editor closed in %.1f s." % (time.time() - began))
            return
        # Not its child processes: the engine's servers for traces and cached data also serve other editors.
        kill = subprocess.run(["taskkill", "/PID", str(state["pid"]), "/F"], capture_output=True, text=True,
                              errors="replace", creationflags=NO_WINDOW)
        if not self.wait_for_end(15):
            raise Failure("the editor (pid %d) still runs: it did not close by itself within 60 s, and killing it ended "
                          "with code %d: %s. 'stop' can be tried again. Log: %s"
                          % (state["pid"], kill.returncode, (kill.stderr or kill.stdout).strip(), state["log"]))
        raise Failure("the editor did not close by itself within 60 s and was killed; see " + state["log"])

    def wait_for_end(self, seconds):
        """Whether the editor ended in time. Only then is its session forgotten."""
        end = time.time() + seconds
        while self.session():
            if time.time() > end:
                return False
            time.sleep(0.5)
        self.state_file.unlink()
        return True

    # --- Talking to it -------------------------------------------------------------------------------

    @staticmethod
    def client(port, timeout):
        import mcp_smoke
        return mcp_smoke.Client("http://127.0.0.1:%d/mcp" % port, timeout=timeout)

    def answers(self, port):
        import mcp_smoke
        client = self.client(port, 5)
        try:
            client.initialize()
            return True
        except (mcp_smoke.McpError, OSError, ValueError):
            return False
        finally:
            client.close()

    def ready(self, state):
        """The server answers some time before the editor has finished loading and lets a tool run."""
        try:
            return self.answers(state["port"]) and bool(self.python(
                state, "len(await call_tool('SceneCaptureToolset.SceneCaptureToolset.ListWorlds'))", timeout=30))
        except (Failure, OSError):
            return False

    def tool(self, state, toolset, name, arguments, timeout=None):
        import mcp_smoke
        client = self.client(state["port"], timeout or self.timeout)
        try:
            client.initialize()
            result = client.call("call_tool", {"toolset_name": toolset, "tool_name": name, "arguments": arguments})
        except (mcp_smoke.McpError, ValueError) as error:
            raise Failure(str(error)) from None
        finally:
            client.close()
        text = "\n".join(item.get("text", "") for item in result.get("content") or [])
        if result.get("isError"):
            raise Failure(text)
        try:
            return json.loads(text)["returnValue"]
        except (ValueError, KeyError, TypeError):
            return text

    def python(self, state, code, timeout=None):
        return self.tool(state, PYTHON_TOOLS, "execute_python", {"script": {"content": code}}, timeout)

    # --- What is being tested ------------------------------------------------------------------------

    def stale(self, state):
        """Source files changed after the code the editor runs was built or patched."""
        dll = self.root / "Binaries" / "Win64" / "UnrealEditor-FinalsGame.dll"
        code_time = state.get("patched") or dll.stat().st_mtime
        changed = {p.relative_to(self.root).as_posix() for p in (self.root / "Source").rglob("*")
                   if p.suffix in (".h", ".cpp", ".cs") and p.stat().st_mtime > code_time}
        return sorted(changed.union(state.get("unpatched", [])))

    @staticmethod
    def warn_stale(files):
        if files:
            print("WARNING: the editor may run older code than the source. Use 'compile', or stop and build. Newer: "
                  + ", ".join(files))

    def git(self, *words):
        out = subprocess.run(["git", "-C", str(self.root), *words], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", creationflags=NO_WINDOW)
        return out.stdout if out.returncode == 0 else ""

    # --- Commands ------------------------------------------------------------------------------------

    def status(self):
        state = self.session()
        if not state:
            print("Not running.")
            return
        print("Running: pid %d, port %d, %s\nLog: %s" % (
            state["pid"], state["port"], "ready" if self.ready(state) else "NOT READY", state["log"]))
        self.warn_stale(self.stale(state))

    def compile(self):
        state = self.need_session()
        began = time.time()
        stale = self.stale(state)
        toolset = "LiveCodingToolset.LiveCodingToolset"
        self.tool(state, toolset, "EnableLiveCoding", {})
        while not self.tool(state, toolset, "IsLiveCodingReady", {}):
            if time.time() - began > 60:
                raise Failure("Live Coding did not start within 60 s")
            time.sleep(0.5)
        text = str(self.tool(state, toolset, "CompileLiveCoding", {}))
        if not re.match(r"Result: (Success|NoChanges)", text):
            raise Failure(text)
        if text.startswith("Result: NoChanges") and stale:
            # Not proof that the editor is up to date. When something else, such as an IDE, compiled the new source
            # while the editor was open, Live Coding patches nothing and the editor still runs the old code.
            state["unpatched"] = stale
            self.save(state)
            raise Failure("Live Coding found no changes and patched nothing, although these files are newer than the "
                          "running code: %s. Stop and build, unless only comments changed" % ", ".join(stale))
        if text.startswith("Result: Success"):
            state["patched"] = began
            self.save(state)
        print("%s in %.1f s" % (text.splitlines()[0], time.time() - began))

    def build(self):
        if self.session():
            raise Failure("stop the editor first; it keeps the binaries open")
        batch = self.engine / "Build" / "BatchFiles" / "Build.bat"
        code = subprocess.run([str(batch), "FinalsEditor", "Win64", "Development", "-Project=" + str(self.project),
                               "-WaitMutex"]).returncode
        if code:
            raise Failure("the build failed with code %d" % code)

    def api(self, pattern):
        if not pattern:
            raise Failure("api needs a pattern to search for")
        found = self.tool(self.need_session(), PYTHON_TOOLS, "search_symbols", {"pattern": pattern})
        print(found if isinstance(found, str) else json.dumps(found, indent=1, ensure_ascii=False))

    @staticmethod
    def as_json(result):
        """The editor sends text as it is and anything else as JSON. Text that is not JSON becomes a JSON string."""
        def refuse(constant):  # Python reads NaN and Infinity, JSON does not have them.
            raise ValueError(constant)
        if isinstance(result, str):
            try:
                result = json.loads(result, parse_constant=refuse)
            except ValueError:
                pass
        return json.dumps(result, indent=1, ensure_ascii=False)

    def run(self, script, out):
        if not script:
            raise Failure("run needs a scenario file")
        state = self.need_session()
        script = Path(script)
        out = Path(out) if out else self.root / "Saved" / "Verify" / (
            datetime.datetime.now().strftime("%Y%m%d-%H%M%S_") + script.stem)
        if out.exists() and any(out.iterdir()):
            raise Failure("%s is not empty; earlier results are not overwritten" % out)
        out.mkdir(parents=True, exist_ok=True)
        shutil.copy(script, out / "scenario.py")
        stale = self.stale(state)
        self.warn_stale(stale)
        manifest = {"scenario": script.name,
                    "started": datetime.datetime.now().astimezone().isoformat(timespec="seconds"),
                    "commit": self.git("rev-parse", "HEAD").strip(),
                    "uncommitted": self.git("status", "--porcelain").splitlines(),
                    "source_newer_than_running_code": stale,
                    "environment": "editor, off-screen, all play worlds in one process"}
        (out / "changes.diff").write_text(self.git("diff", "HEAD", "--", "Source", "Scripts"), encoding="utf-8")

        here = Path(__file__).resolve().parent.as_posix()
        prelude = ("import sys, importlib; sys.dont_write_bytecode = True; sys.path.insert(0, %r); import finals_play; "
                   "importlib.reload(finals_play); sys.path.pop(0); play = finals_play.Play(call_tool, %r, %r)\n"
                   % (here, out.as_posix(), state["log"]))
        began = time.time()
        error = result = None
        try:
            result = self.python(state, prelude + script.read_text(encoding="utf-8"))
        except (Failure, OSError) as failure:
            # The scenario starts on the second line of what was sent.
            error = re.sub(r'((?:<script>"|<execute_python>), line |Error: line )(\d+)',
                           lambda m: m.group(1) + str(int(m.group(2)) - 1), str(failure) or type(failure).__name__)
        # A scenario that failed half way leaves its recorders running.
        frames = None
        try:
            frames = self.python(state, "import sys\nPlay = getattr(sys.modules.get('finals_play'), 'Play', None)\n"
                                        "await Play.current.finish() if Play and Play.current else None", timeout=60)
            frames = json.loads(frames) if isinstance(frames, str) and frames.startswith("{") else frames
        except (Failure, OSError) as failure:
            error = (error + "\n" if error else "") + "cleaning up: " + str(failure)
        manifest.update(seconds=round(time.time() - began, 2), completed=error is None, error=error, editor_frames=frames)
        (out / "run.json").write_text(json.dumps(manifest, indent=1, ensure_ascii=False), encoding="utf-8")
        if result not in (None, ""):  # Empty when the scenario has no final value.
            result = self.as_json(result)
            (out / "result.json").write_text(result, encoding="utf-8")
            print(result)
        if frames:
            print("Editor frames: %(frames)d, median %(median_ms)g ms, slowest %(slowest_ms)s ms" % frames)
        print("%s in %.1f s. Results: %s" % ("Completed" if error is None else "FAILED TO COMPLETE", manifest["seconds"], out))
        if error:
            raise Failure(error)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--engine", required=True)
    parser.add_argument("--project", required=True)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--out")
    parser.add_argument("command")
    parser.add_argument("argument", nargs="?")
    args = parser.parse_args()
    editor = Editor(args)
    try:
        if args.command == "run":
            editor.run(args.argument, args.out)
        elif args.command == "api":
            editor.api(args.argument)
        else:
            getattr(editor, args.command)()
    except (Failure, OSError) as failure:
        print("ERROR: %s" % failure, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
