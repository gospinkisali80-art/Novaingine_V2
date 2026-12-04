package com.novaingine.v2;

import java.util.ArrayList;
import java.util.HashMap;

/** Bounded CPU voxel remesher for Meshy3D sculpt meshes. */
final class Meshy3DSculptRemesher {
    static final class Result {
        final float[][] vertices;
        final int[][] faces;
        final float[] mask;
        Result(float[][] vertices,int[][] faces,float[] mask){
            this.vertices=vertices;this.faces=faces;this.mask=mask;
        }
    }

    static Result remesh(float[][] source,int[][] polygons,int resolution) {
        return remesh(source,polygons,null,resolution);
    }

    static Result remesh(float[][] source,int[][] polygons,float[] sourceMask,int resolution) {
        if(source==null||polygons==null||source.length<3||polygons.length<1)
            throw new IllegalArgumentException("The active mesh needs at least one valid surface face.");
        int res=Math.max(16,Math.min(80,resolution));
        float minX=Float.POSITIVE_INFINITY,minY=minX,minZ=minX;
        float maxX=Float.NEGATIVE_INFINITY,maxY=maxX,maxZ=maxX;
        for(float[] p:source){
            if(p==null||p.length<3||!Float.isFinite(p[0])||!Float.isFinite(p[1])||!Float.isFinite(p[2]))
                throw new IllegalArgumentException("Mesh contains invalid coordinates.");
            minX=Math.min(minX,p[0]);minY=Math.min(minY,p[1]);minZ=Math.min(minZ,p[2]);
            maxX=Math.max(maxX,p[0]);maxY=Math.max(maxY,p[1]);maxZ=Math.max(maxZ,p[2]);
        }
        float extent=Math.max(maxX-minX,Math.max(maxY-minY,maxZ-minZ));
        if(extent<1e-5f)throw new IllegalArgumentException("Mesh bounds are too small to remesh.");
        float step=extent/(res-4f);
        minX-=step*2;minY-=step*2;minZ-=step*2;
        int nx=Math.max(4,(int)Math.ceil((maxX-minX)/step)+3);
        int ny=Math.max(4,(int)Math.ceil((maxY-minY)/step)+3);
        int nz=Math.max(4,(int)Math.ceil((maxZ-minZ)/step)+3);
        long total=(long)nx*ny*nz;
        if(total>600000L)throw new IllegalArgumentException("Choose a lower voxel resolution for this mesh.");
        boolean[] solid=new boolean[(int)total];
        // Store mask weights in the same sampled surface voxels as geometry.
        // This lets remeshing transfer painted protection without a costly
        // all-pairs nearest-vertex search after topology has changed.
        float[] sampledMaskSum=sourceMask!=null&&sourceMask.length==source.length
                ?new float[(int)total]:null;
        int[] sampledMaskCount=sampledMaskSum!=null?new int[(int)total]:null;
        int sampled=0;
        for(int[] face:polygons){
            if(face==null||face.length<3)continue;
            for(int k=1;k<face.length-1;k++){
                int ia=face[0],ib=face[k],ic=face[k+1];
                if(ia<0||ib<0||ic<0||ia>=source.length||ib>=source.length||ic>=source.length)
                    throw new IllegalArgumentException("Mesh face index is invalid.");
                float[] a=source[ia],b=source[ib],c=source[ic];
                float ab=dist(a,b),bc=dist(b,c),ca=dist(c,a);
                int divisions=Math.max(1,Math.min(180,(int)Math.ceil(Math.max(ab,Math.max(bc,ca))/(step*.65f))));
                for(int u=0;u<=divisions;u++)for(int v=0;v<=divisions-u;v++){
                    float fu=u/(float)divisions,fv=v/(float)divisions;
                    float wa=1f-fu-fv;
                    int x=clamp(Math.round((a[0]*wa+b[0]*fu+c[0]*fv-minX)/step),0,nx-1);
                    int y=clamp(Math.round((a[1]*wa+b[1]*fu+c[1]*fv-minY)/step),0,ny-1);
                    int z=clamp(Math.round((a[2]*wa+b[2]*fu+c[2]*fv-minZ)/step),0,nz-1);
                    int cell=index(x,y,z,nx,ny);
                    solid[cell]=true;
                    if(sampledMaskSum!=null){
                        float ma=clamp(sourceMask[ia],0f,1f);
                        float mb=clamp(sourceMask[ib],0f,1f);
                        float mc=clamp(sourceMask[ic],0f,1f);
                        sampledMaskSum[cell]+=ma*wa+mb*fu+mc*fv;
                        sampledMaskCount[cell]++;
                    }
                    if(++sampled>2200000)throw new IllegalArgumentException("Mesh is too dense for this voxel resolution.");
                }
            }
        }
        // Keep only voxels sampled from the input surface. Do not flood-fill the
        // enclosed volume: doing so turns hollow GLB meshes into solid blocks and
        // destroys cavities. Surface-only voxelization also accepts open meshes.


        ArrayList<float[]> outV=new ArrayList<>();
        ArrayList<int[]> outF=new ArrayList<>();
        ArrayList<Float> outMask=new ArrayList<>();
        HashMap<Long,Integer> vertexMap=new HashMap<>();
        int[][] dirs={{-1,0,0},{1,0,0},{0,-1,0},{0,1,0},{0,0,-1},{0,0,1}};
        int[][] corners={{0,0,0},{1,0,0},{1,1,0},{0,1,0},
                         {0,0,1},{1,0,1},{1,1,1},{0,1,1}};
        int[][] faceCorners={{0,4,7,3},{1,2,6,5},{0,1,5,4},{3,7,6,2},{0,3,2,1},{4,5,6,7}};
        for(int z=1;z<nz-1;z++)for(int y=1;y<ny-1;y++)for(int x=1;x<nx-1;x++){
            if(!solid[index(x,y,z,nx,ny)])continue;
            for(int side=0;side<6;side++){
                int[] d=dirs[side];
                if(solid[index(x+d[0],y+d[1],z+d[2],nx,ny)])continue;
                int[] quad=new int[4],fc=faceCorners[side];
                for(int q=0;q<4;q++){
                    int[] c=corners[fc[q]];
                    int vx=x+c[0],vy=y+c[1],vz=z+c[2];
                    long key=(((long)vx*ny)+vy)*nz+vz;
                    Integer found=vertexMap.get(key);
                    if(found==null){
                        found=outV.size();vertexMap.put(key,found);
                        outV.add(new float[]{minX+vx*step,minY+vy*step,minZ+vz*step});
                        float maskValue=0f,maskWeight=0f;
                        if(sampledMaskSum!=null){
                            // A remesh vertex is shared by up to eight surface
                            // voxels. Average only sampled neighbours so nearby
                            // painted regions remain localized at the new detail.
                            for(int oz=-1;oz<=0;oz++)for(int oy=-1;oy<=0;oy++)for(int ox=-1;ox<=0;ox++){
                                int sx=vx+ox,sy=vy+oy,sz=vz+oz;
                                if(sx<0||sy<0||sz<0||sx>=nx||sy>=ny||sz>=nz)continue;
                                int sampleIndex=index(sx,sy,sz,nx,ny);
                                int count=sampledMaskCount[sampleIndex];
                                if(count>0){
                                    maskValue+=sampledMaskSum[sampleIndex];
                                    maskWeight+=count;
                                }
                            }
                        }
                        outMask.add(maskWeight>0f?clamp(maskValue/maskWeight,0f,1f):0f);
                    }
                    quad[q]=found;
                }
                outF.add(quad);
            }
        }
        if(outV.size()<4||outF.size()<4)throw new IllegalArgumentException("Voxel remesh could not form a surface. Check the mesh faces and resolution.");
        if(outV.size()>180000)throw new IllegalArgumentException("Remesh result is too dense; choose a lower resolution.");
        float[] remeshedMask=new float[outMask.size()];
        for(int i=0;i<remeshedMask.length;i++)remeshedMask[i]=outMask.get(i);
        return new Result(outV.toArray(new float[0][]),outF.toArray(new int[0][]),remeshedMask);
    }
    private static int index(int x,int y,int z,int nx,int ny){return (z*ny+y)*nx+x;}
    private static int clamp(int v,int lo,int hi){return Math.max(lo,Math.min(hi,v));}
    private static float clamp(float v,float lo,float hi){
        if(!Float.isFinite(v))return lo;
        return Math.max(lo,Math.min(hi,v));
    }
    private static float dist(float[] a,float[] b){return (float)Math.sqrt((a[0]-b[0])*(a[0]-b[0])+(a[1]-b[1])*(a[1]-b[1])+(a[2]-b[2])*(a[2]-b[2]));}
}