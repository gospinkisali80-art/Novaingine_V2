package com.novaingine.v2;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashMap;

/** Bounded CPU voxel remesher for Meshy3D sculpt meshes. */
final class Meshy3DSculptRemesher {
    static final class Result {
        final float[][] vertices;
        final int[][] faces;
        Result(float[][] vertices,int[][] faces){this.vertices=vertices;this.faces=faces;}
    }

    static Result remesh(float[][] source,int[][] polygons,int resolution) {
        if(source==null||polygons==null||source.length<4||polygons.length<4)
            throw new IllegalArgumentException("The active mesh needs closed polygon geometry.");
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
                    solid[index(x,y,z,nx,ny)]=true;
                    if(++sampled>2200000)throw new IllegalArgumentException("Mesh is too dense for this voxel resolution.");
                }
            }
        }
        // Flood-fill empty cells from the padded boundary; enclosed cells become solid.
        boolean[] outside=new boolean[solid.length];
        int[] queue=new int[solid.length];int head=0,tail=0;
        for(int z=0;z<nz;z++)for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            if(x!=0&&y!=0&&z!=0&&x!=nx-1&&y!=ny-1&&z!=nz-1)continue;
            int id=index(x,y,z,nx,ny);
            if(!solid[id]&&!outside[id]){outside[id]=true;queue[tail++]=id;}
        }
        while(head<tail){
            int id=queue[head++],x=id%nx,y=(id/nx)%ny,z=id/(nx*ny);
            if(x>0)tail=visit(id-1,solid,outside,queue,tail);
            if(x+1<nx)tail=visit(id+1,solid,outside,queue,tail);
            if(y>0)tail=visit(id-nx,solid,outside,queue,tail);
            if(y+1<ny)tail=visit(id+nx,solid,outside,queue,tail);
            if(z>0)tail=visit(id-nx*ny,solid,outside,queue,tail);
            if(z+1<nz)tail=visit(id+nx*ny,solid,outside,queue,tail);
        }
        for(int i=0;i<solid.length;i++)if(!outside[i])solid[i]=true;

        ArrayList<float[]> outV=new ArrayList<>();
        ArrayList<int[]> outF=new ArrayList<>();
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
                    }
                    quad[q]=found;
                }
                outF.add(quad);
            }
        }
        if(outV.size()<4||outF.size()<4)throw new IllegalArgumentException("Voxel remesh could not form a surface. Check that the mesh is closed.");
        if(outV.size()>180000)throw new IllegalArgumentException("Remesh result is too dense; choose a lower resolution.");
        return new Result(outV.toArray(new float[0][]),outF.toArray(new int[0][]));
    }
    private static int visit(int id,boolean[] solid,boolean[] outside,int[] queue,int tail){
        if(!solid[id]&&!outside[id]){outside[id]=true;queue[tail++]=id;}return tail;
    }
    private static int index(int x,int y,int z,int nx,int ny){return (z*ny+y)*nx+x;}
    private static int clamp(int v,int lo,int hi){return Math.max(lo,Math.min(hi,v));}
    private static float dist(float[] a,float[] b){return (float)Math.sqrt((a[0]-b[0])*(a[0]-b[0])+(a[1]-b[1])*(a[1]-b[1])+(a[2]-b[2])*(a[2]-b[2]));}
}