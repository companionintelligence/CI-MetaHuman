"""Blender 5 batch export. Input is the prepared June.glb from Companion-Avatar."""
import bpy
import math
import pathlib
import sys

src, out = map(pathlib.Path,sys.argv[sys.argv.index('--')+1:])
out.mkdir(parents=True,exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=str(src))
rig = next(o for o in bpy.context.scene.objects if o.type=='ARMATURE')
parts = [o for o in bpy.context.scene.objects if o.type=='MESH' and o.find_armature()==rig]
face = next(o for o in parts if o.data.shape_keys)
assert len(face.data.shape_keys.key_blocks)==68
bpy.ops.object.select_all(action='DESELECT')
for ob in parts:
    ob.select_set(True)
    for mat in ob.data.materials:
        # Preserve the sRGB base maps and the masked hair alpha explicitly.
        shader = next(n for n in mat.node_tree.nodes if n.type=='BSDF_PRINCIPLED')
        img=shader.inputs['Base Color'].links[0].from_node.image
        img.save_render(str(out/(mat.name+'.png')),scene=bpy.context.scene)
        print('JUNE base',mat.name,img.name, img.size[:])
bpy.context.view_layer.objects.active=face
bpy.ops.object.join()
face.name='June'
face.data.name='June'
rig.name='Armature'
rig.select_set(True)
assert len(face.data.shape_keys.key_blocks)==68
# Retain the imported resting pose with a small four-second breathing cycle.
scene=bpy.context.scene
scene.frame_start,scene.frame_end,scene.render.fps=1,121,30
for bone in rig.pose.bones:
    base = bone.rotation_quaternion.copy()
    for frame in range(1,122,10):
        t=(frame-1)*math.tau/120
        bone.rotation_quaternion=base
        if bone.name in ('Spine','Spine1','Spine2'):
            bone.rotation_quaternion.rotate(__import__('mathutils').Euler((.005*math.sin(t), .003*math.cos(t),0.0)))
        bone.keyframe_insert(data_path='rotation_quaternion',frame=frame)
rig.animation_data.action.name='Breathing'
scene.frame_set(1)
bpy.ops.export_scene.fbx(filepath=str(out/'June.fbx'),use_selection=True,object_types={'ARMATURE','MESH'},
    axis_forward='-Y',axis_up='Z',use_mesh_modifiers=False,add_leaf_bones=False,
    use_armature_deform_only=False,bake_anim=True,bake_anim_use_nla_strips=False,
    bake_anim_use_all_actions=False,bake_anim_simplify_factor=0.0,path_mode='STRIP')
