// Logger file -> one CSV line per second of averages (columns: COLS in analyse.py). Format: firmware/leaf_logfmt.h,
// signals: docs/reference/address-audit.md.  Usage: extract FILE.BIN NUMBER > NUMBER.csv
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <vector>
#include <string>
#include <array>
#include <algorithm>
using namespace std;
struct A{double s=0;int n=0;void add(double v){s+=v;n++;}double m(){return n?s/n:NAN;}void z(){s=0;n=0;}};
int main(int c,char**v){string in=v[1];FILE*f=fopen(v[1],"rb");vector<uint8_t>b;fseek(f,0,SEEK_END);size_t n=ftell(f);rewind(f);b.resize(n);if(fread(b.data(),1,n,f)!=n)return 1;
 auto u32=[&](size_t p){uint32_t x;memcpy(&x,&b[p],4);return x;};
 if(n<32||memcmp(&b[0],"LEAFLOG1",8))return 1;
 int id=atoi(v[2]);uint32_t t=u32(12),su=u32(16),boot=u32(20);double cu=su,cm=t;bool clk=su>1600000000;
 vector<uint32_t>ids;vector<int>dl;vector<array<uint8_t,8>>pv;
 A V,acc,tq,mk,cl,yaw,brk,pos,neg;double ot=NAN,gids=NAN,rpm=NAN,bi=NAN,bv=NAN;int ol=-1,osum=0;bool bnew=false;
 double la=NAN,lo=NAN,al=NAN,gs=NAN,hd=NAN;int fx=0,sat=0;bool gn=false;int mot_l=-1,mot_s=0;int gear=0;
 uint8_t iso[300];int ig=0,il=0;double cmin=NAN;int cno=0;bool cnew=false;double soc=NAN,cmed=NAN,tb=NAN,c2=NAN,ah=NAN;int turtle=0;
 uint32_t sec=t/1000;
 auto flush=[&](){ if(V.n||gn){double un=clk?cu+((double)sec*1000+500-cm)/1000:NAN;
  printf("%d,%u,%u,%.1f,%.3f,%.4f,%.2f,%.3f,%.3f,%.3f,%.3f,%.2f,%.1f,%.1f,%.0f,%d,%d,%.3f,%.2f,%.7f,%.7f,%.2f,%.2f,%.1f,%d,%d,%d,%.0f,%.0f,%.1f,%.0f,%.0f,%.0f,%.2f,%d\n",id,boot,sec,un,V.m(),acc.m(),tq.m(),mk.m(),pos.m(),neg.m(),cl.m(),yaw.m(),brk.m(),ot,gids,osum,mot_s,bnew?bi:NAN,bnew?bv:NAN,gn?la:NAN,gn?lo:NAN,gn?al:NAN,gn?gs:NAN,gn?hd:NAN,gn?fx:0,gn?sat:0,gear,cnew?cmin:NAN,cnew?(double)cno:NAN,soc,cnew?cmed:NAN,cnew?c2:NAN,tb,ah,turtle);turtle=0;}
  V.z();acc.z();tq.z();mk.z();cl.z();yaw.z();brk.z();pos.z();neg.z();osum=0;mot_s=0;bnew=false;gn=false;cnew=false;};
 size_t p=32;
 while(p<n){uint8_t h=b[p++];
  if(h<0xF0){if(h>=ids.size()||p>=n)break;uint8_t m=b[p++];auto&d=pv[h];bool bad=false;for(int i=0;i<dl[h];i++)if(m>>i&1){if(p>=n){bad=true;break;}d[i]=b[p++];}if(bad)break;
   uint32_t I=ids[h];auto*x=d.data();
   switch(I){
   case 0x284:V.add((x[4]<<8|x[5])/100.0);break;
   case 0x292:{int a=x[0]<<4|x[1]>>4;if(a!=4095)acc.add((a-2028)*0.01);int y=x[3]<<4|x[4]>>4;if(y!=4095)yaw.add((y-2048)*0.1);brk.add(x[6]);}break;
   case 0x176:{int r=x[2]<<8|x[3];rpm=r==65535?NAN:r;}break;
   case 0x180:{int r=x[2]<<4|x[3]>>4;if(r&0x800)r-=4096;double T=r*0.305;if(!isnan(rpm)){tq.add(T);double k=T*rpm*2*M_PI/60000;mk.add(k);pos.add(k>0?k:0);neg.add(k<0?k:0);}}break;
   case 0x510:{cl.add((x[3]>>1&63)*0.25);int o=x[2]>>4;if(o!=15){if(ol>=0)osum+=(o-ol+15)%15;ol=o;} if(x[7]!=255)ot=x[7]/2.0-40; if(x[0]!=255){if(mot_l>=0)mot_s+=(x[0]-mot_l+255)%255;mot_l=x[0];}}break;
   case 0x5BC:if(!(x[5]&0x10)){int g=x[0]<<2|x[1]>>6;if(g<1000)gids=g;}break;
   case 0x55B:{int q=x[0]<<2|x[1]>>6;if(q<=1000)soc=q/10.0;}break;
   case 0x5C0:if(x[0]>>6==2)tb=(x[2]>>1)-40;break;
   case 0x50D:if(x[5]&8)turtle=1;break;
   case 0x421:gear=x[0];break;
   case 0x7BB:{int k=x[0]>>4;if(k==1){il=(x[0]&15)<<8|x[1];ig=6;if(il<300)memcpy(iso,x+2,6);else il=0;}else if(k==2&&il){for(int i=1;i<8&&ig<il;i++)iso[ig++]=x[i];if(ig>=il){if(iso[0]==0x61&&iso[1]==1&&il>=30){int32_t a=(int32_t)((uint32_t)iso[8]<<24|iso[9]<<16|iso[10]<<8|iso[11]);bi=a/1024.0;bv=(iso[20]<<8|iso[21])/100.0;if(il>=38)ah=(iso[35]<<16|iso[36]<<8|iso[37])/10000.0;if(bv>250&&bv<420)bnew=true;} if(iso[0]==0x61&&iso[1]==2&&il>=194){int lo_=99999,k2=0,bad=0;for(int i=0;i<96;i++){int mv=iso[2+2*i]<<8|iso[3+2*i];if(mv<1500||mv>4400)bad=1;if(mv<lo_){lo_=mv;k2=i+1;}}if(!bad){cmin=lo_;cno=k2;cnew=true;vector<int>q;for(int i=0;i<96;i++)q.push_back(iso[2+2*i]<<8|iso[3+2*i]);c2=q[17];nth_element(q.begin(),q.begin()+48,q.end());cmed=q[48];}}il=0;}}}break;
   }}
  else{ if(h==0xF0)t++;else if(h==0xF1)t+=b[p++];else if(h==0xF2){t=u32(p);p+=4;}
   else if(h==0xF3){ids.push_back(u32(p));dl.push_back(min<int>(b[p+4],8));pv.push_back({});p+=5;}
   else if(h==0xF4){int L=b[p];if(p+1+L>n)break;auto*q=&b[p+1];int32_t a,o,l;memcpy(&a,q,4);memcpy(&o,q+4,4);memcpy(&l,q+8,4);uint16_t s;memcpy(&s,q+12,2);la=a/1e7;lo=o/1e7;al=l/100.0;gs=s*.036;sat=q[16];fx=q[17];hd=q[18]==255?NAN:q[18]/10.;gn=true;p+=1+L;}
   else if(h==0xF5){cu=u32(p);cm=u32(p+4);clk=true;p+=8;}
   else if(h==0xF6)p+=4;else break;
   if(t/1000!=sec){flush();sec=t/1000;}}
 }flush();}
