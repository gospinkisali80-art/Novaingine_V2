package com.novaingine.v2;

import org.junit.Test;
import static org.junit.Assert.*;

public class Meshy3DSculptRemesherTest {
    private static float[][] cube(float half) {
        return new float[][]{
            {-half,-half,-half},{half,-half,-half},{half,half,-half},{-half,half,-half},
            {-half,-half,half},{half,-half,half},{half,half,half},{-half,half,half}
        };
    }
    private static int[][] cubeFaces(int offset) {
        return new int[][]{
            {offset,offset+1,offset+2,offset+3},
            {offset+4,offset+7,offset+6,offset+5},
            {offset,offset+4,offset+5,offset+1},
            {offset+1,offset+5,offset+6,offset+2},
            {offset+2,offset+6,offset+7,offset+3},
            {offset+3,offset+7,offset+4,offset}
        };
    }

    @Test public void remeshesClosedCubeSurface() {
        Meshy3DSculptRemesher.Result result =
            Meshy3DSculptRemesher.remesh(cube(1f), cubeFaces(0), 28);
        assertTrue(result.vertices.length > 8);
        assertTrue(result.faces.length > 6);
    }

    @Test public void preservesPaintedMaskWeightsAcrossVoxelRemesh() {
        float[] sourceMask={1f,0f,0f,0f,0f,0f,0f,0f};
        Meshy3DSculptRemesher.Result result =
            Meshy3DSculptRemesher.remesh(cube(1f),cubeFaces(0),sourceMask,28);
        assertEquals("Every remeshed vertex needs one mask value",
                result.vertices.length,result.mask.length);
        boolean foundPaintedRegion=false;
        for(float value:result.mask){
            assertTrue("Mask values must stay in [0,1]",value>=0f&&value<=1f);
            if(value>0.001f)foundPaintedRegion=true;
        }
        assertTrue("Remeshing must transfer the painted corner mask",foundPaintedRegion);
    }

    @Test public void acceptsSingleOpenQuadSurface() {
        float[][] plane = {
            {-1f,-1f,0f},{1f,-1f,0f},{1f,1f,0f},{-1f,1f,0f}
        };
        Meshy3DSculptRemesher.Result result =
            Meshy3DSculptRemesher.remesh(plane, new int[][]{{0,1,2,3}}, 24);
        assertTrue(result.vertices.length >= 4);
        assertTrue(result.faces.length >= 4);
    }

    @Test public void preservesInteriorOfHollowBox() {
        float[][] outer = cube(1f);
        float[][] inner = cube(.48f);
        float[][] vertices = new float[16][3];
        System.arraycopy(outer,0,vertices,0,8);
        System.arraycopy(inner,0,vertices,8,8);
        int[][] faces = new int[12][];
        System.arraycopy(cubeFaces(0),0,faces,0,6);
        System.arraycopy(cubeFaces(8),0,faces,6,6);

        Meshy3DSculptRemesher.Result result =
            Meshy3DSculptRemesher.remesh(vertices,faces,36);
        for (float[] v : result.vertices) {
            boolean insideCavity = Math.abs(v[0]) < .25f
                && Math.abs(v[1]) < .25f && Math.abs(v[2]) < .25f;
            assertFalse("Remesh filled the hollow centre", insideCavity);
        }
    }

    @Test public void acceptsDenseTriangulatedOpenSurface() {
        int side=24;
        float[][] vertices=new float[side*side][3];
        for(int y=0;y<side;y++) for(int x=0;x<side;x++) {
            vertices[y*side+x]=new float[]{
                -1f+2f*x/(side-1), -1f+2f*y/(side-1), 0f
            };
        }
        int[][] faces=new int[(side-1)*(side-1)*2][3];
        int f=0;
        for(int y=0;y<side-1;y++) for(int x=0;x<side-1;x++) {
            int a=y*side+x,b=a+1,c=a+side,d=c+1;
            faces[f++]=new int[]{a,b,d};
            faces[f++]=new int[]{a,d,c};
        }
        Meshy3DSculptRemesher.Result result =
            Meshy3DSculptRemesher.remesh(vertices,faces,32);
        assertTrue(result.vertices.length >= 4);
        assertTrue(result.faces.length >= 4);
    }

    @Test(expected=IllegalArgumentException.class)
    public void rejectsInvalidFaceIndices() {
        Meshy3DSculptRemesher.remesh(
            cube(1f), new int[][]{{0,1,99}}, 24);
    }
}
