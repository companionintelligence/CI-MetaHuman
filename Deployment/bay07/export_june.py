"""Blender 5 batch export. Input is the prepared June.glb from Companion-Avatar."""
import bpy
import math
import pathlib
import sys

args = sys.argv[sys.argv.index('--')+1:]
src, out = map(pathlib.Path, args[:2])
scalp = args[2:] == ['--groom']
if args[2:] and not scalp:
    raise SystemExit('Expected June.glb outdir [--groom]')
out.mkdir(parents=True,exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=str(src))
rig = next(o for o in bpy.context.scene.objects if o.type=='ARMATURE')
parts = [o for o in bpy.context.scene.objects if o.type=='MESH' and o.find_armature()==rig]
face = next(o for o in parts if o.data.shape_keys)
assert len(face.data.shape_keys.key_blocks)==68
if scalp:
    # Only trim whole disconnected rear hair islands from this known topology.
    # Preserve the face, eyelashes, weights and all of the original shape keys.
    import bmesh
    head = rig.matrix_world @ rig.pose.bones['Head'].head
    trimmed = {}
    for ob in parts:
        mat = ob.data.materials[0].name
        if mat not in ('f007_head', 'f007_opacity'):
            continue
        bm = bmesh.new()
        bm.from_mesh(ob.data)
        remaining = set(bm.verts)
        remove = []
        while remaining:
            queue = [remaining.pop()]
            for vertex in queue:
                for edge in vertex.link_edges:
                    other = edge.other_vert(vertex)
                    if other in remaining:
                        queue.append(other)
                        remaining.remove(other)
            depth = min((ob.matrix_world @ v.co - head).y for v in queue)
            if (mat == 'f007_opacity' and depth > 0) or (len(queue) == 68 and depth > .083):
                remove.extend(queue)
        trimmed[mat] = len(remove)
        bmesh.ops.delete(bm, geom=remove, context='VERTS')
        bm.to_mesh(ob.data)
        bm.free()
    if trimmed != {'f007_head': 136, 'f007_opacity': 416}:
        raise ValueError('Unsupported June topology: %s' % trimmed)
    print('JUNE trim', trimmed)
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
bpy.ops.export_scene.fbx(filepath=str(out/('JuneScalp.fbx' if scalp else 'June.fbx')),use_selection=True,object_types={'ARMATURE','MESH'},
    axis_forward='-Y',axis_up='Z',use_mesh_modifiers=False,add_leaf_bones=False,
    use_armature_deform_only=False,bake_anim=True,bake_anim_use_nla_strips=False,
    bake_anim_use_all_actions=False,bake_anim_simplify_factor=0.0,path_mode='STRIP')
