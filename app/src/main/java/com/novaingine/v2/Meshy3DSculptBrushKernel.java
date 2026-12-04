package com.novaingine.v2;

/**
 * Deterministic geometry kernels for Meshy3D's 25 sculpt tools.
 *
 * The viewport owns hit testing, projection, pressure, masking and object
 * transforms. This class owns only the actual per-vertex operation, so each
 * brush can be regression-tested without an Android View or touchscreen.
 */
final class Meshy3DSculptBrushKernel {
    static final int BRUSH_COUNT = 25;

    private Meshy3DSculptBrushKernel() {}

    static boolean apply(
            int brush,
            float[] position,
            float[] normal,
            float[] neighborAverage,
            int neighborCount,
            float[] planePoint,
            float[] planeNormal,
            float[] dragWorld,
            float[] towardCenterWorld,
            float[] radialWorld,
            float screenDx,
            float screenDy,
            float distancePixels,
            float radiusPixels,
            float worldRadius,
            float dragX,
            float dragY,
            float amount,
            float influence,
            float signed,
            boolean boundaryVertex,
            float[] mask,
            int vertexIndex) {
        if (brush < 0 || brush >= BRUSH_COUNT || position == null || position.length < 3
                || normal == null || normal.length < 3) return false;

        float nx=normal[0], ny=normal[1], nz=normal[2];
        float normalLength=length(nx,ny,nz);
        if (normalLength < 1.0e-7f) { nx=0f; ny=0f; nz=1f; }
        else { nx/=normalLength; ny/=normalLength; nz/=normalLength; }

        float pnX=planeNormal!=null&&planeNormal.length>2?planeNormal[0]:0f;
        float pnY=planeNormal!=null&&planeNormal.length>2?planeNormal[1]:0f;
        float pnZ=planeNormal!=null&&planeNormal.length>2?planeNormal[2]:1f;
        float planeLength=length(pnX,pnY,pnZ);
        if(planeLength<1.0e-7f){pnX=0f;pnY=0f;pnZ=1f;}
        else{pnX/=planeLength;pnY/=planeLength;pnZ/=planeLength;}

        float px=planePoint!=null&&planePoint.length>2?planePoint[0]:0f;
        float py=planePoint!=null&&planePoint.length>2?planePoint[1]:0f;
        float pz=planePoint!=null&&planePoint.length>2?planePoint[2]:0f;
        float planeDistance=(position[0]-px)*pnX+(position[1]-py)*pnY+(position[2]-pz)*pnZ;

        float influence01=clamp(influence,0f,1f);
        float signedAmount=amount*signed;
        float dx=position[0],dy=position[1],dz=position[2];
        float oldMask=mask!=null&&vertexIndex>=0&&vertexIndex<mask.length
                ?clamp(mask[vertexIndex],0f,1f):0f;

        switch(brush) {
            case 0: // Draw: accumulate a normal-aligned ridge.
                position[0]+=nx*signedAmount;
                position[1]+=ny*signedAmount;
                position[2]+=nz*signedAmount;
                break;

            case 1: // Smooth: isotropic one-ring Laplacian relaxation.
                if(neighborCount>0&&neighborAverage!=null) {
                    float blend=0.34f*influence01;
                    position[0]+=(neighborAverage[0]-position[0])*blend;
                    position[1]+=(neighborAverage[1]-position[1])*blend;
                    position[2]+=(neighborAverage[2]-position[2])*blend;
                }
                break;

            case 2: // Grab: translate the patch in the camera plane.
                addScaled(position,dragWorld,1f*influence01);
                break;

            case 3: { // Inflate: expand normal volume and softly push its footprint outward.
                float rx=radialWorld!=null?radialWorld[0]:0f;
                float ry=radialWorld!=null?radialWorld[1]:0f;
                float rz=radialWorld!=null?radialWorld[2]:0f;
                float projection=rx*nx+ry*ny+rz*nz;
                rx-=nx*projection;ry-=ny*projection;rz-=nz*projection;
                float rl=length(rx,ry,rz);
                if(rl>1.0e-7f){rx/=rl;ry/=rl;rz/=rl;}
                position[0]+=nx*signedAmount*1.12f+rx*signedAmount*.16f;
                position[1]+=ny*signedAmount*1.12f+ry*signedAmount*.16f;
                position[2]+=nz*signedAmount*1.12f+rz*signedAmount*.16f;
                break;
            }

            case 4: { // Pinch: pull vertices toward the stroke centre in the tangent plane.
                float tx=towardCenterWorld!=null?towardCenterWorld[0]:0f;
                float ty=towardCenterWorld!=null?towardCenterWorld[1]:0f;
                float tz=towardCenterWorld!=null?towardCenterWorld[2]:0f;
                float dot=tx*nx+ty*ny+tz*nz;
                tx-=nx*dot;ty-=ny*dot;tz-=nz*dot;
                float tl=length(tx,ty,tz);
                if(tl>1.0e-7f){tx/=tl;ty/=tl;tz/=tl;}
                position[0]+=tx*Math.abs(amount)*1.45f*signed;
                position[1]+=ty*Math.abs(amount)*1.45f*signed;
                position[2]+=tz*Math.abs(amount)*1.45f*signed;
                break;
            }

            case 5: // Flatten: converge from either side to the stroke-start plane.
                position[0]-=pnX*planeDistance*.62f*influence01;
                position[1]-=pnY*planeDistance*.62f*influence01;
                position[2]-=pnZ*planeDistance*.62f*influence01;
                break;

            case 6: { // Crease: carve a groove and pinch both groove shoulders inward.
                float radial=radiusPixels>0f?clamp(1f-distancePixels/radiusPixels,0f,1f):0f;
                float cut=Math.abs(amount)*(.72f+.28f*radial);
                position[0]-=nx*cut*signed;
                position[1]-=ny*cut*signed;
                position[2]-=nz*cut*signed;
                float pinch=radial*influence01*.12f*signed;
                position[0]+=(px-position[0])*pinch;
                position[1]+=(py-position[1])*pinch;
                position[2]+=(pz-position[2])*pinch;
                break;
            }

            case 7: // Mask: change protection weights only; geometry must remain untouched.
                if(mask!=null&&vertexIndex>=0&&vertexIndex<mask.length)
                    mask[vertexIndex]=clamp(oldMask+influence01*.8f,0f,1f);
                break;

            case 8: // Clay: build volume while softly pressing it toward a stable plane.
                position[0]+=nx*signedAmount*.82f-pnX*planeDistance*influence01*.12f;
                position[1]+=ny*signedAmount*.82f-pnY*planeDistance*influence01*.12f;
                position[2]+=nz*signedAmount*.82f-pnZ*planeDistance*influence01*.12f;
                break;

            case 9: // Scrape: remove only the high side of the stroke plane.
                if(planeDistance>0f) {
                    float cut=Math.min(planeDistance,Math.abs(amount)*1.25f)*influence01;
                    position[0]-=pnX*cut*signed;
                    position[1]-=pnY*cut*signed;
                    position[2]-=pnZ*cut*signed;
                }
                break;

            case 10: { // Layer: accumulate toward a fixed offset from the stroke plane.
                float target=Math.max(.02f,worldRadius*.17f);
                float correction=clamp(target-planeDistance,-worldRadius*.22f,worldRadius*.22f);
                float move=correction*influence01*signed;
                position[0]+=nx*move;
                position[1]+=ny*move;
                position[2]+=nz*move;
                break;
            }

            case 11: // Unmask: reduce protection weights only.
                if(mask!=null&&vertexIndex>=0&&vertexIndex<mask.length)
                    mask[vertexIndex]=clamp(oldMask-influence01*.9f,0f,1f);
                break;

            case 12: { // Blob: rounded dome profile with a stronger centre and soft shoulders.
                float radial=radiusPixels>0f?clamp(1f-distancePixels/radiusPixels,0f,1f):0f;
                float dome=radial*radial*(3f-2f*radial);
                float move=amount*dome*1.75f*signed;
                position[0]+=nx*move;
                position[1]+=ny*move;
                position[2]+=nz*move;
                break;
            }

            case 13: { // Clay Strips: broad square-ended buildup, unlike the round Clay brush.
                float square=radiusPixels>0f
                        ?Math.max(Math.abs(screenDx),Math.abs(screenDy))/radiusPixels:1f;
                float plateau=(float)Math.pow(clamp(1f-square,0f,1f),1.25f);
                float move=amount*plateau*1.35f*signed;
                position[0]+=nx*move;
                position[1]+=ny*move;
                position[2]+=nz*move;
                break;
            }

            case 14: { // Elastic Deform: drag with spring return toward the start plane.
                addScaled(position,dragWorld,.58f*influence01);
                float spring=planeDistance*.16f*influence01;
                position[0]-=pnX*spring;
                position[1]-=pnY*spring;
                position[2]-=pnZ*spring;
                break;
            }

            case 15: // Snake Hook: extend a narrow patch along the drag and surface normal.
                addScaled(position,dragWorld,1.35f*influence01);
                position[0]+=nx*amount*.88f;
                position[1]+=ny*amount*.88f;
                position[2]+=nz*amount*.88f;
                break;

            case 16: { // Thumb: smear in the stroke direction while compressing the local surface.
                addScaled(position,dragWorld,.66f*influence01);
                if(neighborCount>0&&neighborAverage!=null) {
                    float blend=.16f*influence01;
                    position[0]+=(neighborAverage[0]-position[0])*blend;
                    position[1]+=(neighborAverage[1]-position[1])*blend;
                    position[2]+=(neighborAverage[2]-position[2])*blend;
                }
                position[0]+=nx*amount*.18f;
                position[1]+=ny*amount*.18f;
                position[2]+=nz*amount*.18f;
                break;
            }

            case 17: { // Pose: rotate the patch around the captured stroke-plane normal.
                float angle=(dragX-dragY)*.0025f*influence01;
                angle=clamp(angle,-.35f,.35f);
                float ox=position[0]-px,oy=position[1]-py,oz=position[2]-pz;
                float co=(float)Math.cos(angle),si=(float)Math.sin(angle);
                float dot=pnX*ox+pnY*oy+pnZ*oz;
                float crossX=pnY*oz-pnZ*oy;
                float crossY=pnZ*ox-pnX*oz;
                float crossZ=pnX*oy-pnY*ox;
                position[0]=px+ox*co+crossX*si+pnX*dot*(1f-co);
                position[1]=py+oy*co+crossY*si+pnY*dot*(1f-co);
                position[2]=pz+oz*co+crossZ*si+pnZ*dot*(1f-co);
                break;
            }

            case 18: // Boundary: only operate on true one-face boundary edges.
                if(boundaryVertex) {
                    position[0]+=nx*amount*1.1f*signed;
                    position[1]+=ny*amount*1.1f*signed;
                    position[2]+=nz*amount*1.1f*signed;
                    addScaled(position,dragWorld,.12f*influence01);
                }
                break;

            case 19: { // Slide Relax: relax only along the surface tangent, preserving height.
                if(neighborCount>0&&neighborAverage!=null) {
                    float ox=neighborAverage[0]-position[0];
                    float oy=neighborAverage[1]-position[1];
                    float oz=neighborAverage[2]-position[2];
                    float normalPart=ox*nx+oy*ny+oz*nz;
                    ox-=nx*normalPart;oy-=ny*normalPart;oz-=nz*normalPart;
                    float blend=.48f*influence01;
                    position[0]+=ox*blend;
                    position[1]+=oy*blend;
                    position[2]+=oz*blend;
                }
                break;
            }

            case 20: { // Multiplane Scrape: blend stroke and surface planes before flattening.
                float mx=pnX*.65f+nx*.35f,my=pnY*.65f+ny*.35f,mz=pnZ*.65f+nz*.35f;
                float ml=length(mx,my,mz);
                if(ml>1.0e-7f){mx/=ml;my/=ml;mz/=ml;}
                float d=(position[0]-px)*mx+(position[1]-py)*my+(position[2]-pz)*mz;
                float cut=clamp(d,-worldRadius*.25f,worldRadius*.25f)*.78f*influence01;
                position[0]-=mx*cut;
                position[1]-=my*cut;
                position[2]-=mz*cut;
                break;
            }

            case 21: // Fill: raise only points below the captured surface plane.
                if(planeDistance<0f) {
                    float fill=Math.min(-planeDistance,Math.max(.001f,worldRadius*.12f))*influence01*signed;
                    position[0]+=pnX*fill;
                    position[1]+=pnY*fill;
                    position[2]+=pnZ*fill;
                }
                break;

            case 22: { // Deepen: narrow, gaussian-like groove; sharper than the Crease brush.
                float normalized=radiusPixels>0f?distancePixels/radiusPixels:1f;
                float gaussian=(float)Math.exp(-normalized*normalized*12f);
                float cut=amount*1.9f*gaussian;
                position[0]-=nx*cut*signed;
                position[1]-=ny*cut*signed;
                position[2]-=nz*cut*signed;
                break;
            }

            case 23: { // Nudge: move only along the tangent component of the stroke.
                float tx=dragWorld!=null?dragWorld[0]:0f;
                float ty=dragWorld!=null?dragWorld[1]:0f;
                float tz=dragWorld!=null?dragWorld[2]:0f;
                float normalPart=tx*nx+ty*ny+tz*nz;
                tx-=nx*normalPart;ty-=ny*normalPart;tz-=nz*normalPart;
                addScaled(position,new float[]{tx,ty,tz},.82f*influence01);
                break;
            }

            case 24: { // Simplify: stronger bounded relaxation, avoiding uncontrolled shrinkage.
                if(neighborCount>0&&neighborAverage!=null) {
                    float ox=neighborAverage[0]-position[0];
                    float oy=neighborAverage[1]-position[1];
                    float oz=neighborAverage[2]-position[2];
                    float moveLength=length(ox,oy,oz);
                    float maxMove=Math.max(.001f,worldRadius*.08f)*influence01;
                    if(moveLength>maxMove&&moveLength>1.0e-7f) {
                        float scale=maxMove/moveLength;
                        ox*=scale;oy*=scale;oz*=scale;
                    }
                    position[0]+=ox*.72f;
                    position[1]+=oy*.72f;
                    position[2]+=oz*.72f;
                }
                break;
            }
            default:
                return false;
        }

        if(brush==7||brush==11) {
            return mask!=null&&vertexIndex>=0&&vertexIndex<mask.length
                    &&Math.abs(mask[vertexIndex]-oldMask)>1.0e-7f;
        }
        return Math.abs(position[0]-dx)+Math.abs(position[1]-dy)+Math.abs(position[2]-dz)>1.0e-8f;
    }

    private static void addScaled(float[] target,float[] vector,float scale) {
        if(target==null||vector==null||vector.length<3)return;
        target[0]+=vector[0]*scale;
        target[1]+=vector[1]*scale;
        target[2]+=vector[2]*scale;
    }

    private static float length(float x,float y,float z) {
        return (float)Math.sqrt(x*x+y*y+z*z);
    }

    private static float clamp(float value,float minimum,float maximum) {
        if(Float.isNaN(value)||Float.isInfinite(value))return minimum;
        return Math.max(minimum,Math.min(maximum,value));
    }
}
