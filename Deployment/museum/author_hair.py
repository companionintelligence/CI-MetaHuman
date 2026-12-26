"""Import optional, original June grooms in an empty Unreal staging project."""
import os
from pathlib import Path

import unreal as ue

ROOT = "/Game/JuneMuseum/Hair"
SOURCE = Path(os.environ["MHLLM_JUNE_DIR"])
assets = ue.EditorAssetLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()
M = ue.MaterialEditingLibrary


def import_asset(name, options):
    task = ue.AssetImportTask()
    for field, value in [("filename", str(SOURCE / name)), ("destination_path", ROOT),
                         ("automated", True), ("save", True), ("options", options)]:
        task.set_editor_property(field, value)
    tools.import_asset_tasks([task])
    return [ue.load_asset(s) for s in task.get_editor_property("imported_object_paths")]


def strands(style):
    options = ue.GroomImportOptions()
    conversion = options.get_editor_property("conversion_settings")
    # Guides are head-relative, centimetres. June looks along world -X in the gallery.
    conversion.set_editor_property("rotation", ue.Vector(0, 0, 0))
    conversion.set_editor_property("scale", ue.Vector(-1, 1, 1))
    options.set_editor_property("conversion_settings", conversion)
    groom, = import_asset(style + ".abc", options)
    if not isinstance(groom, ue.GroomAsset):
        raise RuntimeError("Expected a native groom for " + style)
    groups = [g.copy() for g in groom.get_editor_property("hair_groups_physics")]
    if not groups:
        raise RuntimeError("Missing groom groups")
    for group in groups:
        solver = group.get_editor_property("solver_settings")
        solver.set_editor_property("enable_simulation", True)
        solver.set_editor_property("niagara_solver", ue.GroomNiagaraSolvers.COSSERAT_RODS)
        solver.set_editor_property("sub_steps", 5)
        solver.set_editor_property("iteration_count", 8)
        group.set_editor_property("solver_settings", solver)
        forces = group.get_editor_property("external_forces")
        forces.set_editor_property("air_drag", 0.16)
        forces.set_editor_property("gravity_vector", ue.Vector(0, 0, -70))
        forces.set_editor_property("air_velocity", ue.Vector(0, 95, 0))
        group.set_editor_property("external_forces", forces)
        strands_config = group.get_editor_property("strands_parameters")
        # Preserve the initial parting and curvature instead of filtering short guides.
        strands_config.set_editor_property("strands_smoothing", 0.0)
        group.set_editor_property("strands_parameters", strands_config)
        constraints = group.get_editor_property("material_constraints")
        bend = constraints.get_editor_property("bend_constraint")
        bend.set_editor_property("bend_stiffness", 0.3)
        constraints.set_editor_property("bend_constraint", bend)
        contact = constraints.get_editor_property("collision_constraint")
        contact.set_editor_property("solve_collision", True)
        contact.set_editor_property("project_collision", True)
        contact.set_editor_property("strands_viscosity", 0.0)
        contact.set_editor_property("collision_radius", .001)
        constraints.set_editor_property("collision_constraint", contact)
        group.set_editor_property("material_constraints", constraints)
    groom.set_editor_property("hair_groups_physics", groups)
    current = groom.get_editor_property("hair_groups_physics")[0]
    saved_solver = current.get_editor_property("solver_settings")
    if (not saved_solver.get_editor_property("enable_simulation") or
            saved_solver.get_editor_property("niagara_solver") != ue.GroomNiagaraSolvers.COSSERAT_RODS):
        raise RuntimeError("Failed to apply simulation to " + style)
    if not assets.save_loaded_asset(groom, False):
        raise RuntimeError("Failed to save groom")
    ue.log("JUNE_NATIVE_GROOM %s groups %d" % (groom, len(groups)))


def scalp():
    ui = ue.FbxImportUI()
    for field, value in [("import_mesh", True), ("import_animations", True),
                         ("automated_import_should_detect_type", False), ("import_as_skeletal", True),
                         ("import_materials", False), ("import_textures", False),
                         ("mesh_type_to_import", ue.FBXImportType.FBXIT_SKELETAL_MESH)]:
        ui.set_editor_property(field, value)
    ui.skeletal_mesh_import_data.set_editor_property("import_morph_targets", True)
    ui.skeletal_mesh_import_data.set_editor_property("convert_scene", True)
    imported = import_asset("JuneScalp.fbx", ui)
    mesh = next(i for i in imported if isinstance(i, ue.SkeletalMesh))
    shapes = {m.get_name() for m in mesh.get_editor_property("morph_targets")}
    if not {"jawOpen", "eyeBlinkLeft", "eyeBlinkRight"}.issubset(shapes):
        raise RuntimeError("Speech or blink shapes missing")
    ue.log("JUNE_SCALP %s morphs %d" % (mesh, len(shapes)))


def hair_material():
    mat = tools.create_asset("M_JuneHair", ROOT, ue.Material, ue.MaterialFactoryNew())
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_HAIR)
    mat.set_editor_property("used_with_hair_strands", True)
    tint = M.create_material_expression(mat, ue.MaterialExpressionConstant3Vector, -240, 0)
    tint.set_editor_property("constant", ue.LinearColor(.019, .006, .003, 1.0))
    if not M.connect_material_property(tint, "", ue.MaterialProperty.MP_BASE_COLOR):
        raise RuntimeError("Missing hair colour")
    specular = M.create_material_expression(mat, ue.MaterialExpressionConstant, -240, 120)
    specular.set_editor_property("r", .28)
    if not M.connect_material_property(specular, "", ue.MaterialProperty.MP_SPECULAR):
        raise RuntimeError("Missing specular response")
    M.recompile_material(mat)
    if not assets.save_loaded_asset(mat, False):
        raise RuntimeError("Failed to save groom material")


if assets.does_directory_exist(ROOT):
    raise RuntimeError("Author Hair in an empty staging project")
for key in ("bob", "pony", "waves"):
    strands(key)
scalp()
hair_material()
if not assets.save_directory(ROOT, False, True):
    raise RuntimeError("Failed to save dependencies in " + ROOT)
for dependency in ("JuneScalp_Anim", "JuneScalp_PhysicsAsset", "JuneScalp_Skeleton"):
    if not assets.does_asset_exist(ROOT + "/" + dependency):
        raise RuntimeError("Missing dependency " + dependency)
ue.log("JUNE_HAIR_COMPLETE")
