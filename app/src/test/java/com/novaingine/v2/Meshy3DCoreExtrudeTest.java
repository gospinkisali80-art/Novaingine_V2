package com.novaingine.v2;

import org.junit.Test;

import static org.junit.Assert.*;

public class Meshy3DCoreExtrudeTest {
    private static boolean anyVertexMoved(float[][] before, float[][] after) {
        if (before.length != after.length) return true;
        for (int i = 0; i < before.length; i++) {
            for (int axis = 0; axis < 3; axis++) {
                if (Math.abs(before[i][axis] - after[i][axis]) > 1.0e-5f) return true;
            }
        }
        return false;
    }

    @Test
    public void extrudesSingleSelectedFaceAndBuildsSideWalls() {
        Meshy3DCore core = new Meshy3DCore();
        int beforeVertices = core.getVertexCount();
        int beforeFaces = core.getFaceCount();
        float[][] before = core.copyVertices();

        core.selectFace(0, false);
        core.extrudeSelected(0.25f);

        assertTrue("Face extrusion should duplicate the selected face vertices",
                core.getVertexCount() > beforeVertices);
        assertTrue("Face extrusion should create a cap and side walls",
                core.getFaceCount() > beforeFaces);
        assertTrue("Extrusion should move mesh vertices",
                anyVertexMoved(before, core.copyVertices()));
    }

    @Test
    public void faceExtrusionKeepsEveryEdgeManifoldAndClosed() {
        Meshy3DCore core = new Meshy3DCore();
        core.selectFace(0, false);
        core.extrudeSelected(0.5f);

        assertEquals("A solid extrusion must remove the source cap",
                10, core.getFaceCount());
        for (Meshy3DCore.Edge edge : core.getEdges()) {
            assertEquals("Every edge of a closed extruded cube must have exactly two incident faces",
                    2, edge.faces.size());
        }
    }

    @Test
    public void extrudesOppositeDisconnectedFacesIndependently() {
        Meshy3DCore core = new Meshy3DCore();
        int beforeVertices = core.getVertexCount();
        int beforeFaces = core.getFaceCount();

        // On the starter cube, faces 0 and 1 point in opposite directions.
        // Their combined normal is zero, but each selected face must still extrude.
        core.selectFace(0, false);
        core.selectFace(1, true);
        core.extrudeSelected(0.25f);

        assertTrue("Opposite faces should each get a duplicated cap",
                core.getVertexCount() > beforeVertices);
        assertTrue("Opposite faces should each receive boundary side walls",
                core.getFaceCount() > beforeFaces);
    }

    @Test
    public void fullMeshExtrusionDoesNotReturnWhenClosedFaceNormalsCancel() {
        Meshy3DCore core = new Meshy3DCore();
        float[][] before = core.copyVertices();

        // This mirrors Meshy3D's Edit Mode default: all faces selected.
        core.selectAll();
        core.extrudeSelected(0.20f);

        assertTrue("Full-mesh extrusion should offset the selected shell",
                anyVertexMoved(before, core.copyVertices()));
        assertEquals("Shell offset should preserve the original topology",
                before.length, core.getVertexCount());
    }
}
