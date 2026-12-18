"""
Editor-side steps of Prepare-LyraContent.ps1. Runs inside UnrealEditor-Cmd (-run=pythonscript).

Arguments come from environment variables, because paths with spaces do not survive -script=:
  LYRA_CONTENT_MODE=prepare, LYRA_CONTENT_OUT=<out.json>             In the staging project: records the clips as loaded from Lyra's
                                 paths, moves every package under /Game/ThirdParty/Lyra, removes the
                                 redirectors and saves everything.
  LYRA_CONTENT_MODE=verify, LYRA_CONTENT_BEFORE=<before.json>, LYRA_CONTENT_OUT=<out.json>
                                 In Finals: records the same data from /Game/ThirdParty/Lyra and
                                 compares it with what prepare recorded.

Both write JSON. The outcome is also printed as "LyraContent: ..." lines in the log.
"""
import json
import os

import unreal

TARGET_ROOT = "/Game/ThirdParty/Lyra"
# Top-level Lyra folders the manifest uses. Packages are moved from /Game/<folder> to TARGET_ROOT/<folder>.
SOURCE_FOLDERS = ["Characters", "Effects", "PhysicsMaterials", "Weapons"]
# Bones whose pose is sampled to check the animation data itself, not only its settings.
SAMPLED_BONES = ["root", "pelvis", "foot_l", "foot_r", "hand_l", "hand_r", "head", "weapon_r", "ik_hand_gun"]

registry = unreal.AssetRegistryHelpers.get_asset_registry()
# A commandlet starts before the initial asset search finishes. Without a cached registry (first run in a
# new staging project), path queries return nothing until it has, so finish it first.
registry.search_all_assets(True)
registry.wait_for_completion()


def log(message):
    unreal.log("LyraContent: " + message)


def assets_under(path):
    registry.scan_paths_synchronous([path], True)
    return [a for a in registry.get_assets_by_path(path, recursive=True)]


def text(value):
    """A stable string for structs whose Python repr includes an address."""
    if value is None:
        return None
    if isinstance(value, unreal.Object):
        return value.get_path_name()
    if hasattr(value, "export_text"):
        return value.export_text()
    return str(value)


def round_list(values, digits=4):
    return [round(v, digits) for v in values]


def describe_notify(event):
    lib = unreal.AnimationLibrary
    notify = event.get_editor_property("notify")
    state = event.get_editor_property("notify_state_class")
    entry = {
        "name": str(event.get_editor_property("notify_name")),
        "time": round(lib.get_anim_notify_event_trigger_time(event), 4),
        "duration": round(lib.get_anim_notify_event_duration(event), 4),
        "class": notify.get_class().get_path_name() if notify else (state.get_class().get_path_name() if state else None),
    }
    if notify and notify.get_class().get_name() == "AnimNotify_FinalsContextEffect":
        entry["effect"] = text(notify.get_editor_property("effect"))
        entry["socket"] = str(notify.get_editor_property("socket_name"))
        entry["attached"] = bool(notify.get_editor_property("attached"))
        entry["trace"] = bool(notify.get_editor_property("perform_trace"))
    return entry


def describe_sequence(seq):
    lib = unreal.AnimationLibrary
    data = {
        "skeleton": seq.get_editor_property("skeleton").get_path_name(),
        "frames": lib.get_num_frames(seq),
        "length": round(seq.get_play_length(), 4),
        "rate_scale": seq.get_editor_property("rate_scale"),
        "additive_type": str(lib.get_additive_animation_type(seq)),
        "additive_base": str(lib.get_additive_base_pose_type(seq)),
        "ref_pose_seq": text(seq.get_editor_property("ref_pose_seq")),
        "ref_frame_index": seq.get_editor_property("ref_frame_index"),
        "root_motion": lib.is_root_motion_enabled(seq),
        "root_lock": str(lib.get_root_motion_lock_type(seq)),
        "root_lock_forced": lib.is_root_motion_lock_forced(seq),
        "interpolation": str(seq.get_editor_property("interpolation")),
        "bone_compression": text(seq.get_editor_property("bone_compression_settings")),
        "curve_compression": text(lib.get_curve_compression_settings(seq)),
        "sync_markers": sorted((str(m.get_editor_property("marker_name")), round(m.get_editor_property("time"), 4))
                               for m in lib.get_animation_sync_markers(seq)),
        "notifies": sorted((describe_notify(e) for e in lib.get_animation_notify_events(seq)),
                           key=lambda n: (n["time"], n["name"], n["class"] or "")),
        "curves": {},
        "pose": {},
    }
    for name in lib.get_animation_curve_names(seq, unreal.RawCurveTrackTypes.RCT_FLOAT):
        times, values = lib.get_float_keys(seq, name)
        data["curves"][str(name)] = {"keys": len(times), "first": round_list(values[:1]), "last": round_list(values[-1:]),
                                     "sum": round(sum(values), 3)}
    # Component-space pose at the start, middle and end of the clip.
    length = seq.get_play_length()
    options = unreal.AnimPoseEvaluationOptions()
    for t in (0.0, length * 0.5, length):
        pose = unreal.AnimPoseExtensions.get_anim_pose_at_time(seq, t, options)
        sample = {}
        for bone in SAMPLED_BONES:
            xf = unreal.AnimPoseExtensions.get_bone_pose(pose, bone, unreal.AnimPoseSpaces.WORLD)
            sample[bone] = round_list([xf.translation.x, xf.translation.y, xf.translation.z], 2) + round_list(
                [xf.rotation.x, xf.rotation.y, xf.rotation.z, xf.rotation.w], 4)
        data["pose"]["%.3f" % t] = sample
    return data


def describe_blend_space(bs):
    data = {"skeleton": bs.get_editor_property("skeleton").get_path_name()}
    for prop in ("sample_data", "blend_parameters", "additive_type" if hasattr(bs, "additive_type") else None):
        if not prop:
            continue
        try:
            data[prop] = text(bs.get_editor_property(prop)) if prop != "sample_data" else [
                (s.get_editor_property("animation").get_path_name() if s.get_editor_property("animation") else None,
                 round_list([s.get_editor_property("sample_value").x, s.get_editor_property("sample_value").y], 3))
                for s in bs.get_editor_property(prop)]
        except Exception as error:  # Some properties are protected from Python. Record that instead.
            data[prop] = "unreadable: %s" % error
    return data


def describe(root):
    """Everything under root that has data worth comparing, keyed by the path relative to root."""
    result = {}
    for asset in assets_under(root):
        path = str(asset.package_name)
        rel = path[len(root) + 1:]
        obj = unreal.load_asset(path)
        if isinstance(obj, unreal.AnimSequence):
            result[rel] = describe_sequence(obj)
        elif isinstance(obj, unreal.BlendSpace):
            result[rel] = describe_blend_space(obj)
        elif isinstance(obj, unreal.PhysicalMaterial):
            entry = {"class": obj.get_class().get_path_name()}
            if obj.get_class().get_name() == "FinalsPhysicalMaterial":
                entry["tags"] = text(obj.get_editor_property("tags"))
            result[rel] = entry
        else:
            result[rel] = {"class": obj.get_class().get_path_name() if obj else None}
    return result


def prepare(out_path):
    before = {}
    for folder in SOURCE_FOLDERS:
        part = describe("/Game/" + folder)
        before.update({folder + "/" + k: v for k, v in part.items()})
    before = json.loads(json.dumps(before).replace('"/Game/', '"' + TARGET_ROOT + "/").replace("'/Game/", "'" + TARGET_ROOT + "/"))

    tools = unreal.AssetToolsHelpers.get_asset_tools()
    renames = []
    for folder in SOURCE_FOLDERS:
        for asset in assets_under("/Game/" + folder):
            obj = unreal.load_asset(str(asset.package_name))
            new_path = TARGET_ROOT + str(asset.package_path)[len("/Game"):]
            renames.append(unreal.AssetRenameData(obj, new_path, str(asset.asset_name)))
    log("moving %d packages under %s" % (len(renames), TARGET_ROOT))
    try:
        if not tools.rename_assets(renames):
            raise RuntimeError("rename_assets failed")
    except RuntimeError as error:
        # The pose-driver clips under Rig/Poses keep an FK Control Rig. While the skeleton moves, its
        # binding still points at the old object, so the step that removes tracks missing from the
        # skeleton reports an error and skips. These clips have no such tracks, and the move itself
        # completes. Anything else is a real failure. Whether everything moved is checked below.
        if "Rig/Poses/" not in str(error) or "SK_Mannequin" not in str(error):
            raise
        unreal.log_warning("LyraContent: ignored known error while moving: %s" % error)

    # Intended change: Quinn is not prepared, so the procedural Control Rig previews Manny instead.
    rig = unreal.load_asset(TARGET_ROOT + "/Characters/Heroes/Mannequin/Rig/CR_Mannequin_Procedural")
    manny = unreal.load_asset(TARGET_ROOT + "/Characters/Heroes/Mannequin/Meshes/SKM_Manny")
    rig.set_preview_mesh(manny, True)
    log("changed preview mesh of %s to %s" % (rig.get_path_name(), manny.get_path_name()))

    # Save everything, not only what the move touched, so every package is written by this engine version.
    unreal.EditorAssetLibrary.save_directory(TARGET_ROOT, only_if_is_dirty=False, recursive=True)

    # Every referencer was loaded when the packages moved, so the move rewrote their references and the
    # redirectors left at the old paths should be unused. Check that instead of assuming it.
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True,
                                                    include_searchable_names=False, include_soft_management_references=False,
                                                    include_hard_management_references=False)
    old_roots = tuple("/Game/%s/" % f for f in SOURCE_FOLDERS)
    stale = []
    for asset in assets_under(TARGET_ROOT):
        for dep in registry.get_dependencies(asset.package_name, options) or []:
            if str(dep).startswith(old_roots):
                stale.append("%s -> %s" % (asset.package_name, dep))
    if stale:
        for line in stale[:50]:
            unreal.log_error("LyraContent: still references an old path: " + line)
        raise RuntimeError("%d references still point at the old paths" % len(stale))

    left = []
    redirectors = 0
    for folder in SOURCE_FOLDERS:
        for asset in assets_under("/Game/" + folder):
            if str(asset.asset_class_path.asset_name) == "ObjectRedirector":
                redirectors += 1
            else:
                left.append(str(asset.package_name))
    # Only TARGET_ROOT is copied out of the staging project, so whatever stays at the old paths is
    # discarded with it. When the move reports the Control Rig error above, it stops before replacing
    # the rest of the old packages with redirectors, so some originals stay there. They are not
    # referenced (checked above), and the moved copies are compared with Lyra's data in Finals.
    moved = assets_under(TARGET_ROOT)
    log("moved=%d old_path_redirectors=%d old_path_originals=%d" % (len(moved), redirectors, len(left)))
    with open(out_path, "w") as f:
        json.dump({"moved": len(moved), "old_path_originals": left, "assets": before}, f, indent=1, sort_keys=True)
    if len(moved) != len(renames):
        raise RuntimeError("expected %d packages under %s, found %d" % (len(renames), TARGET_ROOT, len(moved)))


def diff(a, b, path=""):
    if isinstance(a, dict) and isinstance(b, dict):
        out = []
        for key in sorted(set(a) | set(b)):
            if key not in a:
                out.append("%s/%s: only after" % (path, key))
            elif key not in b:
                out.append("%s/%s: only before" % (path, key))
            else:
                out.extend(diff(a[key], b[key], path + "/" + key))
        return out
    return [] if a == b else ["%s: %s -> %s" % (path, json.dumps(a)[:200], json.dumps(b)[:200])]


def verify(before_path, out_path):
    with open(before_path) as f:
        before = json.load(f)["assets"]
    # Through JSON, like before, so tuples compare equal to the lists read back.
    after = json.loads(json.dumps(describe(TARGET_ROOT)))
    # Loading does not always compile. Compile every Blueprint (notifies, post-process ABP, Control Rig)
    # so compile errors show up in this log, which the calling script requires to be free of errors.
    blueprints = [a for a in assets_under(TARGET_ROOT) if isinstance(unreal.load_asset(str(a.package_name)), unreal.Blueprint)]
    for asset in blueprints:
        unreal.BlueprintEditorLibrary.compile_blueprint(unreal.load_asset(str(asset.package_name)))
    log("compiled %d blueprints" % len(blueprints))
    differences = diff(before, after)
    with open(out_path, "w") as f:
        json.dump({"compared": len(before), "found": len(after), "differences": differences, "assets": after},
                  f, indent=1, sort_keys=True)
    log("compared=%d found=%d differences=%d" % (len(before), len(after), len(differences)))
    for line in differences[:50]:
        unreal.log_warning("LyraContent: difference " + line)


def main():
    mode = os.environ.get("LYRA_CONTENT_MODE")
    out = os.environ.get("LYRA_CONTENT_OUT")
    if not out or not os.path.isabs(out):
        raise RuntimeError("LYRA_CONTENT_OUT must be an absolute path")
    if mode == "prepare":
        prepare(out)
    elif mode == "verify":
        verify(os.environ["LYRA_CONTENT_BEFORE"], out)
    else:
        raise RuntimeError("LYRA_CONTENT_MODE must be prepare or verify")


main()
