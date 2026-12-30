"""Renders the head from nine sides with nine faces: render.py FOLDER. Takes about 20 minutes.

Needs: pip install bpy numpy scipy pillow. Then: pack.py FOLDER ../../VoiceOrb/head.h"""
import bpy,sys,math,json,numpy as np
import os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import baby
S=bpy.context.scene
bpy.ops.wm.read_factory_settings(use_empty=True); S=bpy.context.scene
S.render.engine='CYCLES'; S.cycles.device='CPU'; S.cycles.use_denoising=True
S.view_settings.view_transform='Standard'; S.render.film_transparent=True
def mat(n): m=bpy.data.materials.new(n); m.use_nodes=True; return m,m.node_tree.nodes,m.node_tree.links
def setp(b,**k):
    for a,v in k.items():
        a=a.replace('_',' ')
        if a in b.inputs: b.inputs[a].default_value=v
def skin():
    m,n,l=mat('skin'); b=n['Principled BSDF']
    setp(b,Roughness=.55,Subsurface_Weight=.55,Subsurface_Scale=.3,Specular_IOR_Level=.32,Coat_Weight=.05,Coat_Roughness=.3)
    b.inputs['Subsurface Radius'].default_value=(1,.45,.3)
    a=n.new('ShaderNodeVertexColor'); a.layer_name='tone'; l.new(a.outputs[0],b.inputs['Base Color'])
    tc=n.new('ShaderNodeTexCoord'); at=n.new('ShaderNodeAttribute'); at.attribute_name='rest'
    n1=n.new('ShaderNodeTexNoise'); n1.inputs['Scale'].default_value=9; n1.inputs['Detail'].default_value=6; l.new(at.outputs['Vector'],n1.inputs['Vector'])
    bp=n.new('ShaderNodeBump'); bp.inputs['Strength'].default_value=.10; bp.inputs['Distance'].default_value=.05; l.new(n1.outputs[0],bp.inputs['Height']); l.new(bp.outputs[0],b.inputs['Normal'])
    return m
def simple(name,col,rough,**k):
    m,n,l=mat(name); b=n['Principled BSDF']; setp(b,Base_Color=(*col,1),Roughness=rough,**k); return m
def eye():
    m,n,l=mat('eye'); b=n['Principled BSDF']; setp(b,Roughness=.04,Specular_IOR_Level=.7,Coat_Weight=1,Coat_Roughness=.02)
    a=n.new('ShaderNodeVertexColor'); a.layer_name='tone'; l.new(a.outputs[0],b.inputs['Base Color']); return m
KEEP={'M_Face':0,'M_BackHead':0,'M_GumsTongue':1,'M_ScleraLeft':2,'M_ScleraRight':2,'M_IrisLeft':2,'M_IrisRight':2,'M_EyeLashes':3,'M_LacrimalFluid':4}
lash,ln,ll=mat('lash'); lb=ln['Principled BSDF']; setp(lb,Base_Color=(.03,.02,.02,1),Roughness=.6,Alpha=.16)
wet,_,_=mat('wet'); setp(wet.node_tree.nodes['Principled BSDF'],Base_Color=(1,1,1,1),Roughness=.03,Transmission_Weight=1,Alpha=.35,IOR=1.33)
MATS=[skin(),simple('gum',(.55,.16,.15),.25,Subsurface_Weight=.4,Subsurface_Scale=.5),eye(),lash,wet]
B=baby.B
def upper(f): return B[f,1].mean()>baby.EYE[0][1]+.1
fi=[i for i,m in enumerate(baby.MAT) if m in KEEP and (m!='M_EyeLashes' or upper(baby.F[i]))]
faces=[baby.F[i] for i in fi]; used=np.unique([v for f in faces for v in f]); remap=-np.ones(len(B),int); remap[used]=range(len(used))
me=bpy.data.meshes.new('h'); me.from_pydata([tuple(p) for p in B[used]],[],[[int(remap[v]) for v in f] for f in faces])
for m in MATS: me.materials.append(m)
me.polygons.foreach_set('material_index',[KEEP[baby.MAT[i]] for i in fi]); me.polygons.foreach_set('use_smooth',[True]*len(faces))
g=baby.g; P=B
tone=np.tile([.80,.52,.42],(len(B),1)).astype(float)
def mix(w,c):
    global tone
    tone=tone*(1-w[:,None])+np.array(c)*w[:,None]
for s in (1,-1):
    mix(.55*g(P,[s*5.2,-1.6,9],[2.6,2.2,4]),[.85,.33,.28])
    # thin baby eyebrows
    bx=s*P[:,0]; arc=5.9+.55*np.exp(-((bx-4.3)/2)**2); w=np.exp(-((P[:,1]-arc)/.34)**2)*baby.ss(1.4,2.4,bx)*baby.ss(6.6,5,bx)*(P[:,2]>5); mix(.33*w,[.30,.17,.11])
mix(.4*g(P,[0,.0,13],[1.6,1.2,2]),[.85,.36,.30])
def lips():
    lo=B+0
    up=-3.55; x=P[:,0]; h=.75*np.clip(1-(np.abs(x)/2.9)**2.2,0,1)
    d=np.abs(P[:,1]+4.05); w=(1-baby.ss(.8,1.15,d/(h*1.35+1e-3)))*(P[:,2]>8)*(np.abs(x)<2.9); return w
mix(.75*lips(),[.72,.23,.22])
fuzz=baby.ss(9.5,13,P[:,1]-.25*np.clip(P[:,2]-2,0,9)*0)*.35*(1-baby.ss(6,9.5,P[:,2])) ; mix(fuzz,[.42,.27,.20])
E0=baby.EYE
for lo,hi,e in ((21451,23021,E0[0]),(23021,24591,E0[1])):
    q=P[lo:hi]-e; rr=np.hypot(q[:,0],q[:,1]); front=q[:,2]>0
    col=np.tile([.86,.84,.84],(hi-lo,1)); a=np.arctan2(q[:,1],q[:,0])
    iris=front&(rr<.86); f=.75+.25*np.sin(a*23+3*np.sin(a*7)); t=np.clip(rr/.86,0,1)
    ic=np.array([.30,.42,.54])*f[:,None]*(0.75+.8*(1-np.abs(t-.62)/.62))[:,None]; ic*=(1-.75*baby.ss(.84,1,t))[:,None]
    col[iris]=ic[iris]; col[front&(rr<.38)]=[.004]*3
    tone[lo:hi]=col
ca=me.color_attributes.new('tone','FLOAT_COLOR','POINT'); ca.data.foreach_set('color',np.c_[tone,np.ones(len(B))][used].ravel())
ra=me.attributes.new('rest','FLOAT_VECTOR','POINT'); ra.data.foreach_set('vector',B[used].ravel())
ob=bpy.data.objects.new('h',me); S.collection.objects.link(ob)
sd=ob.modifiers.new('s','SUBSURF'); sd.levels=sd.render_levels=1
rig=bpy.data.objects.new('rig',None); S.collection.objects.link(rig); ob.parent=rig
# head is y up, z to the viewer; Blender's z is up: turn the object
ob.rotation_euler=(math.pi/2,0,0)
def light(loc,size,power,col=(1,1,1)):
    d=bpy.data.lights.new('l','AREA'); d.size=size; d.energy=power; d.color=col; o=bpy.data.objects.new('l',d); S.collection.objects.link(o); o.location=loc
    from mathutils import Vector
    o.rotation_euler=(Vector((0,-2,2))-Vector(loc)).to_track_quat('-Z','Y').to_euler(); return o
light((-22,-46,30),13,15000)       # key, upper left
light((44,-30,2),24,1500)          # fill
light((-40,22,12),26,15000)        # rims
light((40,24,14),26,19000)
light((0,20,48),18,6000)
w=bpy.data.worlds.new('w'); S.world=w; w.use_nodes=True; w.node_tree.nodes['Background'].inputs[1].default_value=.02
cam=bpy.data.cameras.new('c'); co=bpy.data.objects.new('c',cam); S.collection.objects.link(co); S.camera=co
cam.type='PERSP'; cam.lens=110; cam.sensor_width=36; co.location=(0,-108,3.4); co.rotation_euler=(math.pi/2,0,0)
def pose(e,look=(0,0),yaw=0,pitch=0,open_eyes=True):
    e={'eyeWide_L':.45,'eyeWide_R':.45,'browInnerUp_L':.3,'browInnerUp_R':.3,'mouthSmile_L':.26,'mouthSmile_R':.26,'cheekSquint_L':.1,'cheekSquint_R':.1,**e}
    p=baby.head(e,look); q=p[used].copy()
    # the eyeballs turn towards where it looks
    for lo,hi,c in ((21451,23021,E0[0]),(23021,24591,E0[1])):
        sel=(used>=lo)&(used<hi)
        ay,ax=look[0]*.42,-look[1]*.32
        if ax or ay:
            v=B[used[sel]]-c; R=np.array([[math.cos(ay),0,math.sin(ay)],[0,1,0],[-math.sin(ay),0,math.cos(ay)]])@np.array([[1,0,0],[0,math.cos(ax),-math.sin(ax)],[0,math.sin(ax),math.cos(ax)]])
            pp=B.copy(); pp[used[sel]]=c+v@R.T; w_=baby.warp(pp); q[sel]=w_[used[sel]]
    me.vertices.foreach_set('co',q.ravel()); me.update()
    rig.rotation_euler=(pitch,0,yaw)
def shot(path,w,h,spp):
    S.render.resolution_x=w; S.render.resolution_y=h; S.cycles.samples=spp; S.render.filepath=path
    S.render.image_settings.file_format='PNG'; S.render.image_settings.color_mode='RGBA'; S.render.image_settings.color_depth='16'
    bpy.ops.render.render(write_still=True)
# ---- every side with every face ----
OUT=sys.argv[1]; os.makedirs(OUT,exist_ok=True)
cam.lens=143; cam.shift_y=-.039
V={'base':({},None),
 'm1':({'jawOpen':.13,'mouthLowerDown_L':.15,'mouthLowerDown_R':.15},None),'m2':({'jawOpen':.30,'mouthLowerDown_L':.2,'mouthLowerDown_R':.2,'mouthFunnel':.15},None),'m3':({'jawOpen':.52,'mouthFunnel':.2,'mouthUpperUp_L':.15,'mouthUpperUp_R':.15},None),
 'sad':({'mouthSmile_L':0,'mouthSmile_R':0,'mouthFrown_L':.8,'mouthFrown_R':.8,'mouthShrugLower':.5,'mouthPucker':.15},None),
 'half':({'eyeWide_L':.1,'eyeWide_R':.1,'eyeBlink_L':.5,'eyeBlink_R':.5},None),'shut':({'eyeWide_L':0,'eyeWide_R':0,'eyeBlink_L':1,'eyeBlink_R':1},None),
 'up':({'browInnerUp_L':.8,'browInnerUp_R':.8,'browOuterUp_L':.4,'browOuterUp_R':.4},(.35,.95)),
 'worry':({'browInnerUp_L':1,'browInnerUp_R':1,'eyeWide_L':.1,'eyeWide_R':.1,'eyeSquint_L':.3,'eyeSquint_R':.3},None)}
yaws=[int(x) for x in os.environ.get('YAWS','-4,-3,-2,-1,0,1,2,3,4').split(',')]
for yi in yaws:
    y=math.radians(5*yi)
    for n in os.environ.get('VARS',','.join(V)).split(','):
        e,l=V[n]; gz=-y/.42*.8
        pose(e,(gz+(l[0] if l else 0),l[1] if l else 0),y); shot(f'{OUT}/{yi}_{n}.png',384,488,40)
        print('T',yi,n,flush=True)
