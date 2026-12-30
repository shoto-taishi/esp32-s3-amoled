"""An original baby's head: the average adult of ICT-FaceKit, reshaped by the rules in warp().

Needs https://github.com/USC-ICT/ICT-FaceKit next to it, or its folder in the variable ICT."""
import glob, os, sys
import numpy as np
import scipy.sparse as sp

D = os.environ.get('ICT', 'ICT-FaceKit') + '/FaceXModel/'
def verts(p): return np.array([l.split()[1:4] for l in open(p) if l.startswith('v ')],float)
base=verts(D+'generic_neutral_mesh.obj')
faces=[];mats=[];uv=[];fuv=[];cur=None
for l in open(D+'generic_neutral_mesh.obj'):
    if l.startswith('usemtl'): cur=l.split()[1]
    elif l.startswith('vt '): uv.append([float(x) for x in l.split()[1:3]])
    elif l.startswith('f '):
        p=[q.split('/') for q in l.split()[1:]]
        faces.append([int(q[0])-1 for q in p]); fuv.append([int(q[1])-1 for q in p]); mats.append(cur)
ex={os.path.basename(f)[:-4]:verts(f)-base for f in glob.glob(D+'*.obj') if 'generic' not in f}
B, EX, F, MAT = base, ex, faces, mats
EYE=np.array([[3.195,3.616,8.441],[-3.195,3.616,8.441]])
def g(p,c,r): return np.exp(-(((p-np.array(c))/np.array(r))**2).sum(1))
def ss(a,b,x): t=np.clip((x-a)/(b-a),0,1); return t*t*(3-2*t)
# neighbours for smoothing the skin
nb=[set() for _ in B]
for f in F:
    if f[0]<11248:
        for i in range(len(f)): nb[f[i]].add(f[i-1]); nb[f[i-1]].add(f[i])
r=[];c=[];v=[]
N=len(B)
for i,s in enumerate(nb):
    if s:
        for j in s: r.append(i);c.append(j);v.append(1/len(s))
    else: r.append(i);c.append(i);v.append(1)
L=sp.csr_matrix((v,(r,c)),shape=(N,N))
def smooth_w():
    p=B; w=np.zeros(N); w[:11248]=1
    for e in EYE: w*=1-.97*g(p,e+[0,0,2.2],[2.6,1.0,4])*(p[:,1]>e[1])-.97*g(p,e+[0,0,2.2],[2.6,1.7,4])*(p[:,1]<=e[1])
    w*=1-.97*g(p,[0,-4.2,11],[3.6,1.7,4]); w*=1-.8*g(p,[0,-.6,12],[2.2,1.6,3])
    side=np.abs(p[:,0])>7.6; ear=side&(p[:,1]>-3.5)&(p[:,1]<5.5)&(p[:,2]<3.5)&(p[:,2]>-4.5); w[ear]*=.05
    return w
SW=smooth_w()
def warp(p):
    q=p.copy()
    # fewer bones: the brow, the temples and the folds melt away
    for _ in range(26): q=q+(L@q-q)*SW[:,None]*.6
    # eyes of a real size, more wide than tall, the outer corner a little higher
    for e in EYE:
        s=np.sign(e[0]); w=np.exp(-(((q-e)/[2.5,2.5,3.4])**2).sum(1)**1.5)[:,None]
        q=q+(q-e)*w*[.22,.13,.16]+w*[s*.12,-.25,0]
        q[:,1]+=.035*s*(q[:,0]-e[0])*w[:,0]
    # no brow ridge; the sockets are filled
    q[:,2]-=1.25*g(q,[0,5.5,11],[8.5,2.0,5])
    for e in EYE: q[:,2]+=.75*g(q,e+[.12*e[0],-.2,1.6],[2.9,2.5,5])
    # single lids: one full, smooth surface from the brow down to the lashes, and a fold over the inner corner
    for e in EYE:
        s=np.sign(e[0])
        q[:,2]+=.42*g(q,e+[0,1.5,2.2],[3.0,1.0,2.8])+.45*g(q,e+[0,-1.7,2.2],[2.6,.7,2.5])+.55*g(q,e+[-s*1.9,.6,1.8],[1.0,1.8,2.5])
        q[:,1]-=.20*g(q,e+[0,1.1,2.2],[2.6,.6,2.5])
        w=g(q,[s*1.8,3.5,9.6],[.6,.6,1.6]); q[:,1]-=.14*w; q[:,2]+=.18*w
    q[:,2]+=.12*g(q,[0,4.9,11],[2.2,1.3,3])
    # nose: a short, low button with a soft bridge
    w=g(q,[0,.6,12],[2.5,3.4,2.6]); q[:,2]-=w*np.clip(q[:,2]-9.3,0,9)*.56; q[:,1]+=w*.30
    w=g(q,[0,-.3,11],[2.6,1.5,3]); q[:,0]*=1-.10*w
    q[:,2]-=.45*g(q,[0,2.8,11.4],[1.7,2.0,2.2])
    # mouth: small and full, with corners that turn up a little
    c=np.array([0,-3.45,10.8]); w=np.exp(-(((q-c)/[4.0,2.2,4])**2).sum(1)**1.5)
    q[:,0]*=1-.50*w; q[:,1]=c[1]+(q[:,1]-c[1])*(1+.22*w)+.25*w; q[:,2]+=.75*g(q,[0,-3.4,11],[1.5,1.3,3])
    for s in (1,-1): q[:,1]+=.34*g(q,[s*1.4,-3.3,10.4],[.6,.7,3])
    # a jaw without corners, fat cheeks that hang low, a small round chin on a soft double chin
    k=ss(-1.5,-8.5,q[:,1])*ss(-3,1,q[:,2]); q[:,0]*=1-.10*k
    for s in (1,-1):
        c=[s*4.3,-3.0,8.2]; w=g(q,c,[2.9,3.2,3.8]); q+=np.array([s*.6,-.12,.80])*(w*1.55)[:,None]
        c=[s*6.8,-3.6,4.5]; w=g(q,c,[3.0,4.0,5]); q[:,0]+=s*w*1.55
    q[:,2]+=.55*g(q,[0,-7.0,9.5],[1.6,1.1,3]); q[:,1]+=.6*g(q,[0,-8.6,8],[4,1.6,4])
    q[:,2]+=1.9*g(q,[0,-10.2,6],[6,1.7,4])
    # the face is short, the skull is large but no balloon
    y=q[:,1]; q[:,1]=np.where(y<3,3+(y-3)*.82,y)
    y=q[:,1]; k=ss(-1,9.5,y)*(1-.9*(np.abs(q[:,0])>9.6)*(q[:,1]<4)); k=np.maximum(k,ss(4,-6,q[:,2])*ss(-7,2,y)*.7)
    c=np.array([0,3.4,-.5]); q=c+(q-c)*(1+k[:,None]*np.array([.075,.075,.09]))
    q[:,2]+=.8*g(q,[0,9.0,9.5],[6.5,4.2,6])
    for _ in range(14): q=q+(L@q-q)*SW[:,None]*.6
    # small ears, close to the head
    for s in (1,-1): w=g(q,[s*9.8,.6,-.5],[1.5,3.6,3]); q[:,0]-=s*w*.45; q[:,1]=.6+(q[:,1]-.6)*(1-.10*w)
    # hardly any neck: the head sits on small shoulders
    y=q[:,1]; q[:,1]=np.where(y<-7.6,-7.6+(y+7.6)*.62,y); k=ss(-8.2,-11.5,q[:,1]); q[:,0]*=1+.75*k; q[:,2]-=1.0*k
    return q
def head(e={},look=(0,0)):
    p=B.copy()
    for k,v in e.items(): p=p+EX[k]*v
    if look!=(0,0):
        lx,ly=look
        n={('Out_L' if lx>0 else 'In_L'):abs(lx),('In_R' if lx>0 else 'Out_R'):abs(lx)}
        for k,v in n.items(): p=p+EX['eyeLook'+k]*v
        for s in 'LR': p=p+EX[('eyeLookUp_' if ly>0 else 'eyeLookDown_')+s]*abs(ly)
    return warp(p)
