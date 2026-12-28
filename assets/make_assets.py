from PIL import Image, ImageDraw, ImageFilter
import numpy as np, io, os
SRC='/mnt/user-data/uploads/4230.jpg'
OUT='/home/claude/jbbackup/assets'
HDR=np.array([11,30,64],float)
im=Image.open(SRC).convert('RGB')

def bilinear_bg(a):
    h,w,_=a.shape
    def patch(y,x): return a[max(0,y-6):y+6,max(0,x-6):x+6].reshape(-1,3).mean(0)
    tl,tr,bl,br=patch(6,6),patch(6,w-7),patch(h-7,6),patch(h-7,w-7)
    ys=np.linspace(0,1,h)[:,None,None]; xs=np.linspace(0,1,w)[None,:,None]
    return (tl*(1-xs)*(1-ys)+tr*xs*(1-ys)+bl*(1-xs)*ys+br*xs*ys)

def bake(box,target_w):
    c=im.crop(box); a=np.asarray(c).astype(float)
    bg=bilinear_bg(a)
    dist=np.abs(a-bg).max(axis=2)
    al=np.clip((dist-14)/46.0,0,1)[...,None]
    out=a+(HDR-bg)*(1-al)
    out=np.clip(out,0,255).astype(np.uint8)
    img=Image.fromarray(out)
    h=round(target_w*img.height/img.width)
    return img.resize((target_w,h),Image.LANCZOS)

logo=bake((300,380,2290,1070),640)
logo.save(f'{OUT}/logo_baked.png')
logo.save(f'{OUT}/logo_report.jpg',quality=88)
W,H=logo.size
raw=np.asarray(logo)[:,:,::-1].tobytes()   # BGR top-down, W*3 divisible by 4
assert (W*3)%4==0
open(f'{OUT}/logo.bin','wb').write(raw)
open(f'/home/claude/jbbackup/src/logo_dims.h','w').write(f'#define LOGO_W {W}\n#define LOGO_H {H}\n')
print('logo',W,H,len(raw))

# icon from gear
box=(340,420,980,1040)
c=im.crop(box); a=np.asarray(c).astype(float)
bg=bilinear_bg(a); dist=np.abs(a-bg).max(axis=2)
al=np.clip((dist-34)/30.0,0,1)
h,w=al.shape
yy,xx=np.mgrid[0:h,0:w]
ys_,xs_=np.where(al>0.6); cx,cy=(xs_.min()+xs_.max())/2,(ys_.min()+ys_.max())/2
r=np.hypot(xx-cx,yy-cy)
disc=np.clip((228-r)/6,0,1)
al=np.maximum(al,disc)
al[r>300]=0
rgba=np.dstack([a,al*255]).astype(np.uint8)
ic=Image.fromarray(rgba,'RGBA')
side=max(ic.size); sq=Image.new('RGBA',(side,side),(0,0,0,0)); sq.paste(ic,((side-ic.width)//2,(side-ic.height)//2))
sq.resize((256,256),Image.LANCZOS).save(f'{OUT}/icon.png')
sq.save(f'{OUT}/icon.ico',sizes=[(16,16),(24,24),(32,32),(48,48),(64,64),(128,128),(256,256)])
print('icon ok')
