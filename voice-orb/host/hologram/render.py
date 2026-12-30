"""Renders a head from nine sides with nine faces: render.py FOLDER, or WHO=gorilla render.py FOLDER. Takes about 15 minutes.

Needs: pip install bpy numpy scipy pillow, and pack.py after it."""
import bpy,os,sys,math,json,numpy as np
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import baby
APE=os.environ.get('WHO')=='gorilla'
if APE: import gorilla; baby.warp=gorilla.warp
HAIR=int(os.environ.get('HAIR',18000))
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
    dp=n.new('ShaderNodeAttribute'); dp.attribute_name='deep'; l.new(dp.outputs['Fac'],b.inputs['Subsurface Weight'])
    n1=n.new('ShaderNodeTexNoise'); n1.inputs['Scale'].default_value=9; n1.inputs['Detail'].default_value=6; l.new(at.outputs['Vector'],n1.inputs['Vector'])
    bp=n.new('ShaderNodeBump'); bp.inputs['Strength'].default_value=.10; bp.inputs['Distance'].default_value=.05; l.new(n1.outputs[0],bp.inputs['Height']); l.new(bp.outputs[0],b.inputs['Normal'])
    if APE:                                     # black leather
        l.remove(b.inputs['Subsurface Weight'].links[0]); setp(b,Subsurface_Weight=0,Roughness=.46,Specular_IOR_Level=.55)
        n1.inputs['Scale'].default_value=3.2; n1.inputs['Detail'].default_value=9; n1.inputs['Distortion'].default_value=.6; bp.inputs['Strength'].default_value=.55; bp.inputs['Distance'].default_value=.16
        v=n.new('ShaderNodeTexVoronoi'); v.feature='DISTANCE_TO_EDGE'; v.inputs['Scale'].default_value=3.4; l.new(at.outputs['Vector'],v.inputs['Vector'])
        r=n.new('ShaderNodeMapRange'); r.inputs['From Max'].default_value=.12; l.new(v.outputs[0],r.inputs[0])
        b2=n.new('ShaderNodeBump'); b2.inputs['Strength'].default_value=.16; b2.inputs['Distance'].default_value=.05; l.new(r.outputs[0],b2.inputs['Height']); l.new(bp.outputs[0],b2.inputs['Normal']); l.new(b2.outputs[0],b.inputs['Normal'])
    return m
def simple(name,col,rough,**k):
    m,n,l=mat(name); b=n['Principled BSDF']; setp(b,Base_Color=(*col,1),Roughness=rough,**k); return m
def eye():
    m,n,l=mat('eye'); b=n['Principled BSDF']; setp(b,Roughness=.04,Specular_IOR_Level=.7,Coat_Weight=1,Coat_Roughness=.02)
    a=n.new('ShaderNodeVertexColor'); a.layer_name='tone'; l.new(a.outputs[0],b.inputs['Base Color'])
    gl=n.new('ShaderNodeAttribute'); gl.attribute_name='glint'; b.inputs['Emission Color'].default_value=(1,1,1,1); l.new(gl.outputs['Fac'],b.inputs['Emission Strength'])
    return m
KEEP={'M_Face':0,'M_BackHead':0,'M_GumsTongue':1,'M_Teeth':5,'M_ScleraLeft':2,'M_ScleraRight':2,'M_IrisLeft':2,'M_IrisRight':2,'M_EyeLashes':3,'M_LacrimalFluid':4}
lash,ln,ll=mat('lash'); lb=ln['Principled BSDF']; setp(lb,Base_Color=(.03,.02,.02,1),Roughness=.6,Alpha=.16)
wet,_,_=mat('wet'); setp(wet.node_tree.nodes['Principled BSDF'],Base_Color=(1,1,1,1),Roughness=.03,Transmission_Weight=1,Alpha=.35,IOR=1.33)
if APE: setp(lb,Alpha=.3)
MATS=[skin(),simple('gum',(.12,.035,.033) if APE else (.55,.16,.15),.25,Subsurface_Weight=.4,Subsurface_Scale=.5),eye(),lash,wet,simple('teeth',(.62,.55,.42),.25)]
B=baby.B
def upper(f): return B[f,1].mean()>baby.EYE[0][1]+.1
fi=[i for i,m in enumerate(baby.MAT) if m in KEEP and (APE or m!='M_Teeth') and (m!='M_EyeLashes' or upper(baby.F[i]))]
faces=[baby.F[i] for i in fi]; used=np.unique([v for f in faces for v in f]); remap=-np.ones(len(B),int); remap[used]=range(len(used))
# the skin is one object, the eyes and gums another: else the light inside the skin runs into them and leaves grey rings
parts=[]
for skin_ in (True,False):
    k=[i for i in fi if (KEEP[baby.MAT[i]]==0)==skin_]
    me=bpy.data.meshes.new('h'); me.from_pydata([tuple(p) for p in B[used]],[],[[int(remap[v]) for v in baby.F[i]] for i in k])
    for m in MATS: me.materials.append(m)
    me.polygons.foreach_set('material_index',[KEEP[baby.MAT[i]] for i in k]); me.polygons.foreach_set('use_smooth',[True]*len(k)); parts.append(me)
g=baby.g; P=B
tone=np.tile([.84,.60,.47],(len(B),1)).astype(float)
def mix(w,c):
    global tone
    tone=tone*(1-w[:,None])+np.array(c)*w[:,None]
for s in (1,-1):
    mix(.55*g(P,[s*5.2,-1.6,9],[2.6,2.2,4]),[.88,.38,.31])
    # thin baby eyebrows
    bx=s*P[:,0]; arc=5.95+.32*np.exp(-((bx-4.3)/2)**2); w=np.exp(-((P[:,1]-arc)/.34)**2)*baby.ss(1.4,2.4,bx)*baby.ss(6.6,5,bx)*(P[:,2]>5); mix(.42*w,[.10,.06,.045])
mix(.4*g(P,[0,.0,13],[1.6,1.2,2]),[.85,.36,.30])
def lips():
    x,y=np.abs(P[:,0]),P[:,1]+3.4+.10*baby.ss(1.5,2.6,np.abs(P[:,0]))
    k=np.sqrt(np.clip(1-(x/2.65)**2,0,1)); hi=(.66-.10*np.exp(-(x/.35)**2)+.05*np.exp(-((x-.7)/.4)**2))*k**1.1; lo=1.0*k**.55
    d=np.where(y>0,y/(hi+1e-3),-y/(lo+1e-3)); return (1-baby.ss(.8,1.12,d))*(P[:,2]>8)*(x<2.65)
for s in (1,-1): mix(.6*g(P,[s*3.3,3.9,10.5],[3.4,2.4,4]),[.93,.70,.57])
mix(.75*lips(),[.80,.30,.28])
import hair; mix(.30*hair.where(baby.warp(P)),[.16,.10,.075])
E0=baby.EYE; white=np.zeros(len(P))
for lo,hi,e in ((21451,23021,E0[0]),(23021,24591,E0[1])):
    q=P[lo:hi]-e; rr=np.hypot(q[:,0],q[:,1]); front=q[:,2]>0
    col=np.tile([.97,.96,.95],(hi-lo,1)); a=np.arctan2(q[:,1],q[:,0])
    iris=front&(rr<.76); f=.75+.25*np.sin(a*23+3*np.sin(a*7)); t=np.clip(rr/.76,0,1)
    ic=np.array([.12,.052,.022])*f[:,None]*(0.75+.8*(1-np.abs(t-.62)/.62))[:,None]; ic*=(1-.75*baby.ss(.84,1,t))[:,None]
    col[iris]=ic[iris]; col[front&(rr<.33)]=[.004]*3
    tone[lo:hi]=col; white[lo:hi]=.2*(front&(rr>.80))       # the whites stay bright under the lids
if APE: tone=gorilla.tones(P)
# around the eyes and the mouth the skin is a thin sheet, where light inside it would get lost
deep=.5*np.clip(1-1.6*(g(P,[3.3,3.7,10],[3.6,2.6,5])+g(P,[-3.3,3.7,10],[3.6,2.6,5])+g(P,[0,-3.6,11],[4.2,3.2,5])),0,1)
rig=bpy.data.objects.new('rig',None); S.collection.objects.link(rig)
for me in parts:
    ca=me.color_attributes.new('tone','FLOAT_COLOR','POINT'); ca.data.foreach_set('color',np.c_[tone,np.ones(len(B))][used].ravel())
    ra=me.attributes.new('rest','FLOAT_VECTOR','POINT'); ra.data.foreach_set('vector',B[used].ravel())
    me.attributes.new('deep','FLOAT','POINT').data.foreach_set('value',deep[used])
    me.attributes.new('glint','FLOAT','POINT').data.foreach_set('value',(gorilla.glint(P) if APE else white)[used])
    ob=bpy.data.objects.new('h',me); S.collection.objects.link(ob)
    sd=ob.modifiers.new('s','SUBSURF'); sd.levels=sd.render_levels=1; ob.parent=rig
    ob.rotation_euler=(math.pi/2,0,0)           # head is y up, z to the viewer; Blender's z is up
# short black baby hair
hm,hn,hl=mat('hair'); setp(hn['Principled BSDF'],Base_Color=(.022,.016,.013,1),Roughness=.33,Specular_IOR_Level=.6)
if APE: setp(hn['Principled BSDF'],Base_Color=(.030,.023,.020,1),Roughness=.36)
hp,hw=gorilla.fur(102000) if APE else hair.grow(HAIR); hc=bpy.data.hair_curves.new('hair'); hc.add_curves([hp.shape[1]]*len(hp)); hc.materials.append(hm)
hc.attributes['position'].data.foreach_set('vector',hp.ravel()); hc.attributes.new('radius','FLOAT','POINT').data.foreach_set('value',hw.ravel())
ho=bpy.data.objects.new('hair',hc); S.collection.objects.link(ho); ho.parent=rig; ho.rotation_euler=(math.pi/2,0,0)
def light(loc,size,power,col=(1,1,1)):
    d=bpy.data.lights.new('l','AREA'); d.size=size; d.energy=power; d.color=col; o=bpy.data.objects.new('l',d); S.collection.objects.link(o); o.location=loc
    from mathutils import Vector
    o.rotation_euler=(Vector((0,-2,2))-Vector(loc)).to_track_quat('-Z','Y').to_euler(); return o
if APE:
    for k in gorilla.LIGHTS: light(*k)
else:
    light((-22,-50,24),18,13000)       # key, upper left
    light((44,-30,2),24,1500)          # fill
    light((-40,22,12),26,10500)        # rims
    light((40,24,14),26,15000)
    light((0,20,48),18,8000)
    light((-10,-70,9),14,9500)           # soft, from the front: opens the eyes
w=bpy.data.worlds.new('w'); S.world=w; w.use_nodes=True; w.node_tree.nodes['Background'].inputs[1].default_value=.02
cam=bpy.data.cameras.new('c'); co=bpy.data.objects.new('c',cam); S.collection.objects.link(co); S.camera=co
cam.type='PERSP'; cam.lens=110; cam.sensor_width=36; co.location=(0,-108,3.4); co.rotation_euler=(math.pi/2,0,0)
def pose(e,look=(0,0),yaw=0,pitch=0,open_eyes=True):
    e={**gorilla.FACE,**e} if APE else {'eyeWide_L':.45,'eyeWide_R':.45,'browInnerUp_L':.3,'browInnerUp_R':.3,'mouthSmile_L':.35,'mouthSmile_R':.35,'cheekSquint_L':.1,'cheekSquint_R':.1,**e}
    p=baby.head(e,look); q=p[used].copy()
    # the eyeballs turn towards where it looks
    for lo,hi,c in ((21451,23021,E0[0]),(23021,24591,E0[1])):
        sel=(used>=lo)&(used<hi)
        ay,ax=look[0]*.42,-look[1]*.32
        if ax or ay:
            v=B[used[sel]]-c; R=np.array([[math.cos(ay),0,math.sin(ay)],[0,1,0],[-math.sin(ay),0,math.cos(ay)]])@np.array([[1,0,0],[0,math.cos(ax),-math.sin(ax)],[0,math.sin(ax),math.cos(ax)]])
            pp=B.copy(); pp[used[sel]]=c+v@R.T; w_=baby.warp(pp); q[sel]=w_[used[sel]]
    for me in parts: me.vertices.foreach_set('co',q.ravel()); me.update()
    hc.attributes['position'].data.foreach_set('vector',(hp+(hair.moved(p) if APE else 0)).astype('f4').ravel()); ho.update_tag(); hc.update_tag()
    rig.rotation_euler=(pitch,0,yaw)
def shot(path,w,h,spp,rows=None):                # rows: only this part of the height, from the top, 0 to 1
    S.render.use_border=rows is not None; S.render.use_crop_to_border=False
    if rows: S.render.border_min_x,S.render.border_max_x,S.render.border_min_y,S.render.border_max_y=0,1,1-rows[1],1-rows[0]
    S.render.resolution_x=w; S.render.resolution_y=h; S.cycles.samples=spp; S.render.filepath=path
    S.render.image_settings.file_format='PNG'; S.render.image_settings.color_mode='RGBA'; S.render.image_settings.color_depth='16'
    bpy.ops.render.render(write_still=True)
# ---- every side with every face ----
OUT=sys.argv[1]; os.makedirs(OUT,exist_ok=True)
cam.lens=143; cam.shift_y=-.039
V={'base':({},None),
 'm1':({'jawOpen':.13,'mouthLowerDown_L':.15,'mouthLowerDown_R':.15},None),'m2':({'jawOpen':.30,'mouthLowerDown_L':.2,'mouthLowerDown_R':.2,'mouthFunnel':.15},None),'m3':({'jawOpen':.52,'mouthFunnel':.2,'mouthUpperUp_L':.15,'mouthUpperUp_R':.15},None),
 'sad':({'mouthSmile_L':0,'mouthSmile_R':0,'mouthFrown_L':.8,'mouthFrown_R':.8,'mouthShrugLower':.5,'mouthPucker':.15},None),
 'half':({'eyeWide_L':.4,'eyeWide_R':.4,'eyeBlink_L':.5,'eyeBlink_R':.5},None),'shut':({'eyeWide_L':0,'eyeWide_R':0,'eyeBlink_L':1,'eyeBlink_R':1},None),
 'up':({'browInnerUp_L':.8,'browInnerUp_R':.8,'browOuterUp_L':.4,'browOuterUp_R':.4},(.35,.95)),
 'worry':({'browInnerUp_L':1,'browInnerUp_R':1,'eyeWide_L':.6,'eyeWide_R':.6,'eyeSquint_L':.3,'eyeSquint_R':.3},None)}
if APE:                                         # its jaw has further to go
    V['m1']=({'jawOpen':.25,'mouthLowerDown_L':.2,'mouthLowerDown_R':.2},None); V['m2']=({'jawOpen':.6,'mouthLowerDown_L':.3,'mouthLowerDown_R':.3},None); V['m3']=({'jawOpen':1,'mouthUpperUp_L':.3,'mouthUpperUp_R':.3,'mouthLowerDown_L':.3,'mouthLowerDown_R':.3},None)
SPP=int(os.environ.get('SPP',40))
yaws=[int(x) for x in os.environ.get('YAWS','-4,-3,-2,-1,0,1,2,3,4').split(',')]
for yi in yaws:
    y=math.radians(5*yi)
    for n in os.environ.get('VARS',','.join(V)).split(','):
        e,l=V[n]; gz=-y/.42*.8
        pose(e,(gz+(l[0] if l else 0),l[1] if l else 0),y); shot(f'{OUT}/{yi}_{n}.png',384,488,SPP,(.22,.56) if n in ('half','shut','up','worry') else (.53,1) if n!='base' else None)
        print('T',yi,n,flush=True)
