// Deterministic maths for lockstep (Death Road Together). The game's trigonometry came from the CPU's x87 fsin
// (its sinf, 0x4c8670) and from msvcrt.dll (sin, atan2, pow): both can round differently on another processor or
// another Windows build, and in lockstep one different bit is enough for the PCs' games to drift apart (zombies
// steer with these). These versions use only + - * / and exact bit operations, which every x86 does the same way
// (IEEE 754), so every PC gets the same answer to the last bit. Accuracy: within a few units in the last place.
// install() points the game at them (the sinf entry and the msvcrt imports); dmath_test.cpp checks them.
#pragma once
#include <stdint.h>
#include <string.h>
namespace dmath {

inline double bits_to(uint64_t b){double d;memcpy(&d,&b,8);return d;}
inline uint64_t to_bits(double d){uint64_t b;memcpy(&b,&d,8);return b;}
inline bool is_nan(double x){return (to_bits(x)&0x7fffffffffffffffull)>0x7ff0000000000000ull;}
inline bool is_inf(double x){return (to_bits(x)&0x7fffffffffffffffull)==0x7ff0000000000000ull;}
inline double fabs_(double x){return bits_to(to_bits(x)&0x7fffffffffffffffull);}
inline double nan_(){return bits_to(0x7ff8000000000000ull);}
// round to the nearest integer (halves away from zero), for |x| < 2^52
inline double round_(double x){
    double a=fabs_(x);if(!(a<4503599627370496.0))return x;
    double r=(double)(int64_t)(a+0.5);return x<0?-r:r;
}

// sin and cos on [-pi/4, pi/4] (fdlibm's kernel polynomials)
inline double k_sin(double x){
    const double S1=-1.66666666666666324348e-01,S2=8.33333333332248946124e-03,S3=-1.98412698298579493134e-04,
                 S4=2.75573137070700676789e-06,S5=-2.50507602534068634195e-08,S6=1.58969099521155010221e-10;
    double z=x*x;return x+x*z*(S1+z*(S2+z*(S3+z*(S4+z*(S5+z*S6)))));
}
inline double k_cos(double x){
    const double C1=4.16666666666666019037e-02,C2=-1.38888888888741095749e-03,C3=2.48015872894767294178e-05,
                 C4=-2.75573143513906633035e-07,C5=2.08757232129817482790e-09,C6=-1.13596475577881948265e-11;
    double z=x*x;return 1.0-0.5*z+z*z*(C1+z*(C2+z*(C3+z*(C4+z*(C5+z*C6)))));
}
// x = n*(pi/2) + r, |r| <= pi/4 (Cody-Waite, pi/2 in three parts: exact for |x| up to about 1e9)
inline double reduce(double x,int64_t &n){
    const double inv=6.36619772367581382433e-01,P1=1.57079632673412561417e+00,P2=6.07710050650619224932e-11,P3=2.02226624879595063154e-21;
    double k=round_(x*inv);n=(int64_t)k;
    return ((x-k*P1)-k*P2)-k*P3;
}
inline double sin(double x){
    if(is_nan(x)||is_inf(x))return nan_();
    if(fabs_(x)<7.85398163397448278999e-01)return k_sin(x);
    int64_t n;double r=reduce(x,n);
    switch(n&3){case 0:return k_sin(r);case 1:return k_cos(r);case 2:return -k_sin(r);default:return -k_cos(r);}
}
inline double cos(double x){
    if(is_nan(x)||is_inf(x))return nan_();
    if(fabs_(x)<7.85398163397448278999e-01)return k_cos(x);
    int64_t n;double r=reduce(x,n);
    switch(n&3){case 0:return k_cos(r);case 1:return -k_sin(r);case 2:return -k_cos(r);default:return k_sin(r);}
}

// atan for 0 <= x <= 1: below tan(pi/12) a series; above, atan(x) = pi/6 + atan((x*sqrt3 - 1)/(sqrt3 + x))
inline double atan01(double x){
    const double Sqrt3=1.73205080756887719318,Pi6=5.23598775598298815659e-01,T=2.67949192431122696e-01;
    double base=0;
    if(x>T){x=(x*Sqrt3-1.0)/(Sqrt3+x);base=Pi6;}
    // |x| <= 0.2680: the series to x^27 is good to about 1e-17
    double z=x*x,s=0;
    for(int k=27;k>=3;k-=2)s=(k%4==1?1.0:-1.0)/k+z*s; // (x - x^3/3 + x^5/5 ...) = x*(1 + z*s')
    return base+x*(1.0+z*s);
}
inline double atan(double x){
    if(is_nan(x))return x;
    const double Pi2=1.57079632679489655800;
    double a=fabs_(x),r=a<=1.0?atan01(a):Pi2-atan01(1.0/a);
    return x<0?-r:r;
}
inline double atan2(double y,double x){
    const double Pi=3.14159265358979311600,Pi2=1.57079632679489655800;
    if(is_nan(x)||is_nan(y))return nan_();
    bool yneg=to_bits(y)>>63,xneg=to_bits(x)>>63;
    if(y==0)return xneg?(yneg?-Pi:Pi):y;      // (+-0, x>=+0) = +-0; (+-0, x<=-0) = +-pi
    if(x==0)return yneg?-Pi2:Pi2;
    if(is_inf(x)){
        if(is_inf(y))return (yneg?-1:1)*(xneg?3*Pi/4:Pi/4);
        return xneg?(yneg?-Pi:Pi):(yneg?-0.0:0.0);
    }
    if(is_inf(y))return yneg?-Pi2:Pi2;
    double a=fabs_(y)>fabs_(x)?Pi2-atan01(fabs_(x)/fabs_(y)):atan01(fabs_(y)/fabs_(x));
    if(xneg)a=Pi-a;
    return yneg?-a:a;
}

// log and exp, for pow
inline double log(double x){
    if(is_nan(x)||x<0)return nan_();
    if(x==0)return bits_to(0xfff0000000000000ull);
    if(is_inf(x))return x;
    uint64_t b=to_bits(x);int e=int((b>>52)&0x7ff);
    if(!e){x*=18014398509481984.0;b=to_bits(x);e=int((b>>52)&0x7ff)-54;} // (subnormal: scale by 2^54)
    e-=1023;double m=bits_to((b&0x000fffffffffffffull)|0x3ff0000000000000ull); // m in [1,2)
    if(m>1.41421356237309514547){m*=0.5;e++;}
    const double Ln2hi=6.93147180369123816490e-01,Ln2lo=1.90821492927058770002e-10;
    double s=(m-1.0)/(m+1.0),z=s*s,t=0;       // log(m) = 2 atanh(s), |s| <= 0.1716
    for(int k=23;k>=3;k-=2)t=1.0/k+z*t;
    double lm=2.0*s*(1.0+z*t);
    return e*Ln2hi+(lm+e*Ln2lo);
}
inline double exp(double x){
    if(is_nan(x))return x;
    if(x>709.78)return bits_to(0x7ff0000000000000ull);
    if(x<-745.2)return 0.0;
    const double Inv=1.44269504088896338700,Ln2hi=6.93147180369123816490e-01,Ln2lo=1.90821492927058770002e-10;
    double k=round_(x*Inv);double r=(x-k*Ln2hi)-k*Ln2lo; // |r| <= 0.347
    double s=1.0;for(int i=14;i>=1;i--)s=1.0+r*s/i;      // 1 + r + r^2/2! + ... + r^14/14!
    int n=int(k);
    // s * 2^n in two steps (n may be outside the normal range)
    int n1=n/2,n2=n-n1;
    return s*bits_to(uint64_t(n1+1023)<<52)*bits_to(uint64_t(n2+1023)<<52);
}
inline bool is_int(double y){return fabs_(y)<4503599627370496.0?round_(y)==y:true;}
inline double pow(double x,double y){
    if(y==0)return 1.0;
    if(x==1.0)return 1.0;
    if(is_nan(x)||is_nan(y))return nan_();
    // small whole powers: exact by repeated squaring (as exact as a product of those numbers can be)
    if(is_int(y)&&fabs_(y)<=64){
        int64_t n=(int64_t)fabs_(y);double r=1.0,b=x;
        while(n){if(n&1)r*=b;b*=b;n>>=1;}
        return y<0?1.0/r:r;
    }
    if(x==0)return y<0?bits_to(0x7ff0000000000000ull):0.0;
    if(x<0){
        if(!is_int(y))return nan_();
        double r=exp(y*log(-x));
        double half=y*0.5;return round_(half)==half?r:-r;
    }
    return exp(y*log(x));
}

}

// ---------------------------------------------------------------- hooking them in (lockstep.h's import patching)
namespace dmath {
inline double __cdecl hook_sin(double x){return dmath::sin(x);}
inline double __cdecl hook_atan2(double y,double x){return dmath::atan2(y,x);}
inline double __cdecl hook_pow(double x,double y){return dmath::pow(x,y);}
// the game's own sinf (0x4c8670: fld [esp+4]; fsin; ...): its result stays in st0 (as a double here)
inline double __cdecl hook_sinf(float x){return dmath::sin(double(x));}
inline bool install(){
    bool ok=lockstep::patch_import("msvcrt.dll","sin",(void*)hook_sin)!=nullptr;
    ok&=lockstep::patch_import("msvcrt.dll","atan2",(void*)hook_atan2)!=nullptr;
    ok&=lockstep::patch_import("msvcrt.dll","pow",(void*)hook_pow)!=nullptr;
    uint8_t *site=(uint8_t*)uintptr_t(0x4c8670);
    static const uint8_t want[6]={0xd9,0x44,0x24,0x04,0xd9,0xfe};
    if(memcmp(site,want,6))return false;
    DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
    site[0]=0xE9;int32_t rel=int32_t(uint32_t(uintptr_t(&hook_sinf))-(0x4c8670+5));memcpy(site+1,&rel,4);
    VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
    return ok;
}
}
