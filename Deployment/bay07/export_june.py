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
scene.frame_start, scene.frame_end, scene.render.fps = 1, 481, 30
axes = {b.name: (rig.matrix_world @ b.matrix).to_quaternion() for b in rig.pose.bones}
rest = {b.name: b.rotation_quaternion.copy() for b in rig.pose.bones}


def turn(name, x, y, z):
    bone = rig.pose.bones[name]
    q = axes[name]
    delta = Euler(tuple(map(math.radians, (x, y, z)))).to_quaternion()
    bone.rotation_quaternion = rest[name] @ q.inverted() @ delta @ q
    bone.keyframe_insert(data_path='rotation_quaternion', frame=frame)


# Four matching four-second phrases. The runtime holds the first section
# when listening, plays one of the other three when speaking and returns
# at a shared neutral pose. Feet and pelvis stay at their imported marks.
def arc(phase, start, stop):
    u = min(1., max(0., (phase - start) / (stop - start)))
    return math.sin(math.pi * u) ** 2


for frame in range(1, scene.frame_end + 1, 3):
    section, sample = divmod(frame - 1, 120)
    u = sample / 120
    breath = math.sin(math.tau * u)
    weight = math.sin(math.tau * u) ** 3
    left = arc(u, .03, .82) if section == 1 else .65 * arc(u, .3, .99) if section == 3 else 0.
    right = arc(u, .05, .89) if section == 2 else .44 * arc(u, .02, .68) if section == 3 else 0.
    nod = arc(u, .10, .31) - .37 * arc(u, .31, .52) if section else .45 * arc(u, .5, .8)
    lead = left - right
    # Spine is also the parent of the hip chains on this rig. Leave it fixed.
    turn('Spine1', .72 * breath - .85 * nod, 1.1 + .65 * weight, -5.5 - 2 * lead + .7 * weight)
    turn('Spine2', .39 * breath, -.5, -2 + .9 * weight - 3 * lead)
    turn('Neck', -.62 * breath, -.65, 3 + 2 * lead)
    turn('Head', -.4 * breath - 3.7 * nod, -2.5 * weight + lead, 4.5 + 2 * lead - 1.4 * weight)
    turn('RightArm', -3 - weight - 16 * right, 3 + 11 * right, 1)
    turn('RightForearm', -14 + 2 * weight - 62 * right, -4 * right, 4 + 11 * right)
    turn('RightHand', -10 * right, 29 * right, 8 * right)
    turn('LeftArm', -4 - 13 * left, -4 - 10 * left, 1)
    turn('LeftForearm', -43 - 32 * left, 1, -25 + 29 * left)
    turn('LeftHand', -3 - 7 * left, -27 * left, -9 + 7 * left)
scene.frame_set(1)
start = {b.name: b.matrix.copy() for b in rig.pose.bones}
for frame in (1, 61, 121, 181, 241, 301, 361, 421, 481):
    scene.frame_set(frame)
    for name in ('LeftHand', 'RightHand', 'Head'):
        p = rig.matrix_world @ rig.pose.bones[name].head
        print('June pose', frame, name, tuple(round(x, 3) for x in p))
    for name in ('LeftFoot', 'RightFoot', 'LeftHand', 'RightHand', 'Head'):
        if name.endswith('Foot') or (frame - 1) % 120 == 0:
            assert (rig.pose.bones[name].matrix.translation - start[name].translation).length < .0001, name
rig.animation_data.action.name='Breathing'
scene.frame_set(1)
bpy.ops.export_scene.fbx(filepath=str(out/'June.fbx'),use_selection=True,object_types={'ARMATURE','MESH'},
    axis_forward='-Y',axis_up='Z',use_mesh_modifiers=False,add_leaf_bones=False,
    use_armature_deform_only=False,bake_anim=True,bake_anim_use_nla_strips=False,
    bake_anim_use_all_actions=False,bake_anim_simplify_factor=0.0,path_mode='STRIP')
