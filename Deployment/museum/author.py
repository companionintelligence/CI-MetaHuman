"""Author a separate optional June gallery map. Run with UnrealEditor -ExecutePythonScript in an empty staging project."""
import os
from pathlib import Path

import unreal as ue

ROOT = "/Game/JuneMuseum"
MAP = ROOT + "/Gallery"
SOURCE = Path(os.environ["MHLLM_JUNE_DIR"])
M = ue.MaterialEditingLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
assets = ue.EditorAssetLibrary


def load_file(path, folder, options=None):
    task = ue.AssetImportTask()
    for k, v in [("filename", str(SOURCE / path)), ("destination_path", ROOT + folder),
                 ("automated", True), ("save", True), ("replace_existing", False)]:
        task.set_editor_property(k, v)
    if options:
        task.set_editor_property("options", options)
    tools.import_asset_tasks([task])
    result = [ue.load_asset(n) for n in task.get_editor_property("imported_object_paths")]
    if not result:
        raise RuntimeError("Import failed for " + path)
    return result


def surface(name, texture=None, alpha=False, display=False):
    mat = tools.create_asset(name, ROOT, ue.Material, ue.MaterialFactoryNew())
    mat.set_editor_property("two_sided", True)
    source = ue.MaterialExpressionVertexColor
    if texture:
        source = ue.MaterialExpressionTextureSampleParameter2D if display else ue.MaterialExpressionTextureSample
    node = M.create_material_expression(mat, source, -300, 0)
    if texture:
        node.set_editor_property("texture", texture)
        if display:
            node.set_editor_property("parameter_name", "Image")
    if display:
        mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    else:
        mat.set_editor_property("used_with_skeletal_mesh", True)
        mat.set_editor_property("used_with_morph_targets", True)
    out = ue.MaterialProperty.MP_EMISSIVE_COLOR if display else ue.MaterialProperty.MP_BASE_COLOR
    if not M.connect_material_property(node, "RGB" if texture else "", out):
        raise RuntimeError("No colour source on " + name)
    if alpha:
        mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT if display else ue.BlendMode.BLEND_MASKED)
        pin = ue.MaterialProperty.MP_OPACITY if display else ue.MaterialProperty.MP_OPACITY_MASK
        if not M.connect_material_property(node, "A", pin):
            raise RuntimeError("No alpha on " + name)
    M.recompile_material(mat)
    if not assets.save_loaded_asset(mat):
        raise RuntimeError("Could not save " + name)
    return mat


def build():
    if assets.does_directory_exist(ROOT):
        raise RuntimeError("JuneMuseum already exists. Use an empty staging project to protect your assets.")
    if not levels.new_level(MAP):
        raise RuntimeError("Could not create gallery")
    ui = ue.FbxImportUI()
    for key, val in [("import_mesh", True), ("import_animations", True),
                     ("automated_import_should_detect_type", False), ("import_as_skeletal", True),
                     ("import_materials", False), ("import_textures", False),
                     ("mesh_type_to_import", ue.FBXImportType.FBXIT_SKELETAL_MESH)]:
        ui.set_editor_property(key, val)
    ui.skeletal_mesh_import_data.set_editor_property("import_morph_targets", True)
    ui.skeletal_mesh_import_data.set_editor_property("convert_scene", True)
    load_file("June.fbx", "/Guide", ui)
    registry = ue.AssetRegistryHelpers.get_asset_registry()
    files = registry.get_assets_by_path(ROOT + "/Guide", recursive=True)
    imported = {str(f.asset_class_path.asset_name): ue.load_asset(str(f.package_name)) for f in files}
    mesh = imported["SkeletalMesh"]
    shapes = {m.get_name() for m in mesh.get_editor_property("morph_targets")}
    if not {"jawOpen", "eyeBlinkLeft", "eyeBlinkRight"}.issubset(shapes):
        raise RuntimeError("Missing June speech and blink shapes")
    actor = actors.spawn_actor_from_class(ue.SkeletalMeshActor, ue.Vector(0,0,0), ue.Rotator(yaw=-90))
    actor.set_actor_label("June")
    actor.set_editor_property("tags", ["MuseumGuide"])
    skel = actor.skeletal_mesh_component
    skel.set_skeletal_mesh(mesh)
    for i, slot in enumerate(mesh.get_editor_property("materials")):
        key = str(slot.get_editor_property("material_slot_name"))
        if key not in ("f007_body", "f007_opacity", "f007_head"):
            raise RuntimeError("Unknown June material " + key)
        tex = load_file(key + ".png", "/Albedo")[0]
        skel.set_material(i, surface("M_" + key, tex, key == "f007_opacity"))
    skel.set_editor_property("animation_mode", ue.AnimationMode.ANIMATION_SINGLE_NODE)
    data = skel.get_editor_property("animation_data")
    data.set_editor_property("anim_to_play", imported["AnimSequence"])
    data.set_editor_property("saved_looping", True)
    data.set_editor_property("saved_playing", True)
    skel.set_editor_property("animation_data", data)
    surface("M_Vertex", display=True)
    surface("M_Display", tex, display=True)
    surface("M_Overlay", tex, alpha=True, display=True)
    # Legacy FBX import saves the primary mesh alone on Linux. The skeleton,
    # physics asset and animation are independently authored packages.
    if not assets.save_directory(ROOT, only_if_is_dirty=False, recursive=True):
        raise RuntimeError("Could not save the imported animation assets")
    if not levels.save_current_level():
        raise RuntimeError("Failed to save gallery")
    ue.log("MUSEUM_AUTHORED morphs=%s height=%.2f" % (len(shapes), mesh.get_bounds().box_extent.z * 2))


build()
