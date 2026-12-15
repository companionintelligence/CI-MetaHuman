"""Blender 5 batch export. Input is the prepared June.glb from Companion-Avatar."""
import bpy
import math
from mathutils import Euler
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
# June faces -Y in Blender. Apply turns in actor space. The two arms have
# different bone rolls and the incoming GLB already has a relaxed pose.
scene = bpy.context.scene
scene.frame_start, scene.frame_end, scene.render.fps = 1, 361, 30
axes = {b.name: (rig.matrix_world @ b.matrix).to_quaternion() for b in rig.pose.bones}
rest = {b.name: b.rotation_quaternion.copy() for b in rig.pose.bones}


def turn(name, x, y, z):
    bone = rig.pose.bones[name]
    q = axes[name]
    delta = Euler(tuple(map(math.radians, (x, y, z)))).to_quaternion()
    bone.rotation_quaternion = rest[name] @ q.inverted() @ delta @ q
    bone.keyframe_insert(data_path='rotation_quaternion', frame=frame)


# A continuous listening pose, independent of the speech-driven facial rig.
# Angle the shoulders, counterturn the head, and rest one hand by the waist.
# Two small outward beats ease back at different points in the breath cycle.
for frame in range(scene.frame_start, scene.frame_end + 1, 5):
    t = (frame - 1) * math.tau / (scene.frame_end - 1)
    breath = math.sin(3 * t)
    weight = math.sin(t)
    open_hand = ((1 - math.cos(2 * t)) / 2) ** 3 * (.8 + .2 * weight)
    turn('Spine', .35 * breath, 1.15 + .55 * weight, -5)
    turn('Spine1', .32 * breath, 0, -2 + .85 * weight)
    turn('Spine2', .38 * breath, -.5, -2 + .7 * weight)
    turn('Neck', -.65 * breath, -.65, 4)
    turn('Head', -.4 * breath + .8 * math.sin(4*t), -1.6 * weight, 5 - weight)
    turn('RightArm', -2 - weight, 3, 0)
    turn('RightForearm', -9 + 2 * weight, 0, 2)
    turn('LeftArm', -4 - 6 * open_hand, -4 - 3 * open_hand, 1)
    turn('LeftForearm', -48 - 16 * open_hand, 1, -28 + 25 * open_hand)
    turn('LeftHand', -3 - 6 * open_hand, -13 * open_hand, -9)
scene.frame_set(1)
start = {b.name: b.matrix.copy() for b in rig.pose.bones}
for frame in (1, 91, 181, 271, 361):
    scene.frame_set(frame)
    for name in ('LeftHand', 'RightHand', 'Head'):
        p = rig.matrix_world @ rig.pose.bones[name].head
        print('June pose', frame, name, tuple(round(x, 3) for x in p))
for name in ('LeftHand', 'RightHand', 'Head', 'LeftFoot', 'RightFoot'):
    assert (rig.pose.bones[name].matrix.translation - start[name].translation).length < .0001, name
rig.animation_data.action.name='Breathing'
scene.frame_set(1)
bpy.ops.export_scene.fbx(filepath=str(out/'June.fbx'),use_selection=True,object_types={'ARMATURE','MESH'},
    axis_forward='-Y',axis_up='Z',use_mesh_modifiers=False,add_leaf_bones=False,
    use_armature_deform_only=False,bake_anim=True,bake_anim_use_nla_strips=False,
    bake_anim_use_all_actions=False,bake_anim_simplify_factor=0.0,path_mode='STRIP')
