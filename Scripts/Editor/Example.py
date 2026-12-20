# Example: player A moves forward, then aims while strafing; B only watches. Run it with
#   ./Scripts/Editor.ps1 run Scripts/Editor/Example.py
# It shows how to set up, play and observe. It is not a test: it checks nothing about the game.

ready = await play.start()
await play.start_recording("B", "B_sees_A")
async with play.trace() as rows:
    await play.wait(0.5)
    await play.hold("A", "W", seconds=0.5)

    async def picture():
        await play.wait(0.5)
        await play.screenshot("B", "B_sees_A_aiming")
    await play.together(play.hold("A", "D", "RightMouseButton", seconds=1.0), picture())
    await play.wait(1.0)
video = await play.stop_recording()

summary = {}
for world in play.worlds:
    for player in play.names:
        mine = [r for r in rows if r["world"] == world and r["player"] == player]
        summary["%s in world %s" % (player, world)] = {
            "role": mine[0]["role"], "rows": len(mine), "top speed": max(r["speed"] for r in mine),
            "aimed": any(r["aim"] for r in mine), "ends at": [mine[-1]["loc_0"], mine[-1]["loc_1"]]}
{"seconds to start": ready, "video": video, "characters": summary}
