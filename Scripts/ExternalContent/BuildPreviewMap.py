"""
Builds /Game/Finals/Dev/L_LyraAnimPreview, a map to look at the prepared Lyra character, rifle and clips
before the playable character exists. Run it in Finals after Prepare-LyraContent.ps1:

  UnrealEditor-Cmd.exe Finals.uproject -run=pythonscript -script="<this file>"

The map only references /Game/ThirdParty/Lyra, so it can be committed. Without the prepared content it
opens with missing references.

Layout (X is forward for every character):
  Side lineup   One character per clip along X, filmed from the right by Cam_Side.
  Lanes         One character per clip, alone in its lane, with Cam_Shoulder_<clip> (over the right
                shoulder, the planned gameplay view) and Cam_Hands_<clip> (front right, close on the grip).
In the editor, select a camera and use Pilot to look through it. In -game, Cam_Side is the starting view
and the console command "ViewActor <object name>" switches to another. The build log lists the object name
of each camera.
"""
import unreal

MAP = "/Game/Finals/Dev/L_LyraAnimPreview"
LYRA = "/Game/ThirdParty/Lyra"
CLIPS = LYRA + "/Characters/Heroes/Mannequin/Animations/Locomotion/Rifle/"
MANNY = LYRA + "/Characters/Heroes/Mannequin/Meshes/SKM_Manny"
RIFLE = LYRA + "/Weapons/Rifle/Mesh/SK_Rifle"
# The rifle's socket on Manny and its rotation there. Checked from the side: with -90 the muzzle points forward.
RIFLE_SOCKET = "weapon_r"
RIFLE_YAW = -90.0
# Manny faces +Y in mesh space. Turning the actor by -90 makes it face +X.
FACING_YAW = -90.0

LINEUP = ["Idle_Hipfire", "Idle_ADS", "Walk_Fwd", "Jog_Fwd", "Jog_Bwd", "Jog_Left", "Jog_Right"]
LANES = ["Idle_Hipfire", "Idle_ADS", "Jog_Fwd", "Jog_Left", "Jog_Right"]
LINEUP_SPACING = 220.0
LANE_START_Y = -1200.0
LANE_SPACING = 900.0

levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.EditorAssetLibrary


def spawn(cls, location, rotation=None, label=None):
    actor = actors.spawn_actor_from_class(cls, location, rotation or unreal.Rotator())
    if label:
        actor.set_actor_label(label)
    return actor


def character(clip, location, label):
    body = spawn(unreal.SkeletalMeshActor, location, unreal.Rotator(yaw=FACING_YAW), label)
    mesh = body.skeletal_mesh_component
    mesh.set_skeletal_mesh_asset(assets.load_asset(MANNY))
    mesh.set_animation_mode(unreal.AnimationMode.ANIMATION_SINGLE_NODE)
    mesh.set_editor_property("animation_data", unreal.SingleAnimationPlayData(
        anim_to_play=assets.load_asset(CLIPS + "MM_Rifle_" + clip), saved_looping=True, saved_playing=True,
        saved_position=0.0, saved_play_rate=1.0))
    rifle = spawn(unreal.SkeletalMeshActor, location, label=label + "_Rifle")
    rifle.skeletal_mesh_component.set_skeletal_mesh_asset(assets.load_asset(RIFLE))
    rifle.attach_to_actor(body, RIFLE_SOCKET, unreal.AttachmentRule.SNAP_TO_TARGET,
                          unreal.AttachmentRule.SNAP_TO_TARGET, unreal.AttachmentRule.KEEP_WORLD, False)
    rifle.root_component.set_editor_property("relative_rotation", unreal.Rotator(yaw=RIFLE_YAW))
    return body


def text(value, location, yaw):
    actor = spawn(unreal.TextRenderActor, location, unreal.Rotator(yaw=yaw), "Label_" + value)
    component = actor.text_render
    component.set_text(unreal.Text(value))
    component.set_editor_property("world_size", 18.0)
    component.set_editor_property("horizontal_alignment", unreal.HorizTextAligment.EHTA_CENTER)
    component.set_editor_property("text_render_color", unreal.Color(20, 20, 20, 255))


def camera(label, location, target, fov, auto_activate=False):
    rotation = unreal.MathLibrary.find_look_at_rotation(location, target)
    actor = spawn(unreal.CameraActor, location, rotation, label)
    actor.camera_component.set_editor_property("field_of_view", fov)
    actor.camera_component.set_editor_property("constrain_aspect_ratio", False)
    if auto_activate:
        actor.set_editor_property("auto_activate_for_player", unreal.AutoReceiveInput.PLAYER0)
    # ViewActor in -game takes the object name, which differs from the label shown in the editor.
    unreal.log("BuildPreviewMap: camera %s is %s" % (label, actor.get_name()))


# The map is generated: rebuilding empties the existing one and fills it again.
unreal.AssetRegistryHelpers.get_asset_registry().search_all_assets(True)
if assets.does_asset_exist(MAP):
    if not levels.load_level(MAP):
        raise RuntimeError("could not load " + MAP)
    actors.destroy_actors(actors.get_all_level_actors())
elif not levels.new_level(MAP):
    raise RuntimeError("could not create " + MAP)

floor = spawn(unreal.StaticMeshActor, unreal.Vector(0, -2000, 0), label="Floor")
floor.static_mesh_component.set_static_mesh(assets.load_asset("/Engine/BasicShapes/Plane"))
floor.set_actor_scale3d(unreal.Vector(80, 80, 1))
spawn(unreal.DirectionalLight, unreal.Vector(0, 0, 600), unreal.Rotator(pitch=-50, yaw=130), "Sun")
spawn(unreal.SkyAtmosphere, unreal.Vector(0, 0, 0), label="Sky")
sky_light = spawn(unreal.SkyLight, unreal.Vector(0, 0, 300), label="SkyLight")
sky_light.light_component.set_editor_property("real_time_capture", True)
# The default pawn spawns here, out of every camera's view.
spawn(unreal.PlayerStart, unreal.Vector(-6000, -6000, 100), label="PlayerStart")

for i, clip in enumerate(LINEUP):
    x = (i - (len(LINEUP) - 1) / 2.0) * LINEUP_SPACING
    character(clip, unreal.Vector(x, 0, 0), "Side_" + clip)
    text(clip, unreal.Vector(x, 0, 215), 90.0)
camera("Cam_Side", unreal.Vector(0, 1700, 110), unreal.Vector(0, 0, 100), 50.0, auto_activate=True)

for i, clip in enumerate(LANES):
    y = LANE_START_Y - i * LANE_SPACING
    character(clip, unreal.Vector(0, y, 0), "Lane_" + clip)
    text(clip, unreal.Vector(0, y, 215), 180.0)
    # Over the right shoulder (+Y is the character's right), looking where the character faces.
    camera("Cam_Shoulder_" + clip, unreal.Vector(-240, y + 75, 170), unreal.Vector(400, y + 40, 120), 70.0)
    camera("Cam_Hands_" + clip, unreal.Vector(110, y + 120, 150), unreal.Vector(0, y + 5, 125), 35.0)

if not levels.save_current_level():
    raise RuntimeError("could not save " + MAP)
unreal.log("BuildPreviewMap: saved " + MAP)
