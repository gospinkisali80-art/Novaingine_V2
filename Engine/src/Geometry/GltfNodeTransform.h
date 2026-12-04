#pragma once

#include <cmath>
#include "../Camera/Camera.h"

namespace nova {
namespace gltf {

struct NodeTransform {
    // glTF matrices are column-major and multiply column vectors.
    static Vec3 position(const float* m,const Vec3& p) {
        if(!m)return p;
        const float w=m[3]*p.x+m[7]*p.y+m[11]*p.z+m[15];
        const float invW=std::fabs(w)>1.0e-8f?1.0f/w:1.0f;
        return Vec3(
            (m[0]*p.x+m[4]*p.y+m[8]*p.z+m[12])*invW,
            (m[1]*p.x+m[5]*p.y+m[9]*p.z+m[13])*invW,
            (m[2]*p.x+m[6]*p.y+m[10]*p.z+m[14])*invW
        );
    }

    static float linearDeterminant(const float* m) {
        if(!m)return 1.0f;
        const float a=m[0],b=m[4],c=m[8];
        const float d=m[1],e=m[5],f=m[9];
        const float g=m[2],h=m[6],i=m[10];
        return a*(e*i-f*h)+b*(f*g-d*i)+c*(d*h-e*g);
    }

    static bool reversesWinding(const float* m) {
        return linearDeterminant(m)<-1.0e-8f;
    }

    static Vec3 normal(const float* m,const Vec3& n) {
        if(!m)return normalize(n);
        // The inverse-transpose matrix is required for normals under
        // non-uniform scaling. This is the cofactor matrix divided by det(A).
        const float a=m[0],b=m[4],c=m[8];
        const float d=m[1],e=m[5],f=m[9];
        const float g=m[2],h=m[6],i=m[10];
        const float c00=e*i-f*h,c01=f*g-d*i,c02=d*h-e*g;
        const float c10=c*h-b*i,c11=a*i-c*g,c12=b*g-a*h;
        const float c20=b*f-c*e,c21=c*d-a*f,c22=a*e-b*d;
        const float det=a*c00+b*c01+c*c02;
        Vec3 transformed;
        if(std::fabs(det)>1.0e-8f) {
            const float invDet=1.0f/det;
            transformed=Vec3(
                (c00*n.x+c01*n.y+c02*n.z)*invDet,
                (c10*n.x+c11*n.y+c12*n.z)*invDet,
                (c20*n.x+c21*n.y+c22*n.z)*invDet
            );
        } else {
            // Degenerate node scales cannot be inverted; retain a normalized
            // forward-transform approximation instead of producing NaNs.
            transformed=Vec3(
                a*n.x+b*n.y+c*n.z,
                d*n.x+e*n.y+f*n.z,
                g*n.x+h*n.y+i*n.z
            );
        }
        return normalize(transformed);
    }
};

} // namespace gltf
} // namespace nova
