package com.novaingine.v2;

import org.junit.Test;
import static org.junit.Assert.*;

public class Meshy3DCoreSculptPreparationTest {
    @Test
    public void linearSculptTessellationAddsPointsWithoutRoundingCube() {
        Meshy3DCore core = new Meshy3DCore();
        assertEquals(8, core.getVertexCount());
        core.subdivideForSculpt();
        assertTrue(core.getVertexCount() > 8);
        assertEquals(24, core.getFaceCount());

        core.subdivideForSculpt();
        assertEquals(96, core.getFaceCount());
        assertTrue(core.getVertexCount() >= 90);

        float[][] vertices = core.copyVertices();
        float minX=Float.POSITIVE_INFINITY, maxX=Float.NEGATIVE_INFINITY;
        float minY=Float.POSITIVE_INFINITY, maxY=Float.NEGATIVE_INFINITY;
        float minZ=Float.POSITIVE_INFINITY, maxZ=Float.NEGATIVE_INFINITY;
        for (float[] v : vertices) {
            minX=Math.min(minX,v[0]); maxX=Math.max(maxX,v[0]);
            minY=Math.min(minY,v[1]); maxY=Math.max(maxY,v[1]);
            minZ=Math.min(minZ,v[2]); maxZ=Math.max(maxZ,v[2]);
        }
        assertEquals(-1f,minX,1e-5f); assertEquals(1f,maxX,1e-5f);
        assertEquals(-1f,minY,1e-5f); assertEquals(1f,maxY,1e-5f);
        assertEquals(-1f,minZ,1e-5f); assertEquals(1f,maxZ,1e-5f);
    }

    @Test
    public void sculptTessellationKeepsClosedCubeManifold() {
        Meshy3DCore core = new Meshy3DCore();
        core.subdivideForSculpt();
        core.subdivideForSculpt();
        for (Meshy3DCore.Edge edge : core.getEdges()) {
            assertEquals("Every closed cube edge must have two incident faces",
                    2, edge.faces.size());
        }
    }

    @Test
    public void sculptTessellationHandlesTriangularGlbFaces() {
        Meshy3DCore core = new Meshy3DCore();
        float[][] v={{-1,-1,0},{1,-1,0},{1,1,0},{-1,1,0}};
        int[][] f={{0,1,2},{0,2,3}};
        assertTrue(core.importState(Meshy3DCore.stateFromGeometry(v,f)));
        core.subdivideForSculpt();
        assertEquals(6,core.getFaceCount());
        assertTrue(core.getVertexCount()>4);
    }
}
