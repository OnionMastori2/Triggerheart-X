#include <math.h>
#include <string.h>
// t: n*3*8 floats (screen x,y,depth, nx,ny,nz, u,v)
void ras(const float*t,int n,const unsigned char*tex,int tw,int th,unsigned char*im,float*z,int W,int H){
 float L[3]={.35f,.62f,.70f};
 for(int q=0;q<n;q++,t+=24){const float*a=t,*b=t+8,*c=t+16;
  float ar=(b[0]-a[0])*(c[1]-a[1])-(c[0]-a[0])*(b[1]-a[1]); if(fabsf(ar)<1e-6f)continue;
  float mx=fminf(a[0],fminf(b[0],c[0])),Mx=fmaxf(a[0],fmaxf(b[0],c[0])),my=fminf(a[1],fminf(b[1],c[1])),My=fmaxf(a[1],fmaxf(b[1],c[1]));
  int x0=mx<0?0:mx,x1=Mx>W-1?W-1:Mx+1,y0=my<0?0:my,y1=My>H-1?H-1:My+1; if(x1>W-1)x1=W-1; if(y1>H-1)y1=H-1;
  for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
   float l1=((x-a[0])*(c[1]-a[1])-(c[0]-a[0])*(y-a[1]))/ar,l2=((b[0]-a[0])*(y-a[1])-(x-a[0])*(b[1]-a[1]))/ar,l0=1-l1-l2;
   if(l0<0||l1<0||l2<0)continue; float d=l0*a[2]+l1*b[2]+l2*c[2]; int p=y*W+x; if(d<=z[p])continue; z[p]=d;
   float N[3],s=0,m=0; for(int k=0;k<3;k++){N[k]=l0*a[3+k]+l1*b[3+k]+l2*c[3+k];m+=N[k]*N[k];} m=sqrtf(m)+1e-9f;
   for(int k=0;k<3;k++)s+=N[k]/m*L[k]; s=s<0?0:s; float I=.50f+.58f*s; float sp=s>.93f?(s-.93f)*2.2f:0;
   float u=l0*a[6]+l1*b[6]+l2*c[6],v=l0*a[7]+l1*b[7]+l2*c[7]; int tx=u*tw,ty=v*th; tx=tx<0?0:tx>=tw?tw-1:tx; ty=ty<0?0:ty>=th?th-1:ty;
   const unsigned char*T=tex+3*(ty*tw+tx); for(int k=0;k<3;k++){float f=T[k]*I+255*sp; im[3*p+k]=f>255?255:f;}
  }}}
