package com.novaingine.v2;

import org.junit.Test;

import static org.junit.Assert.*;

public class Meshy3DCoreModelingToolsTest {

    private Meshy3DCore twoQuadStrip() {
        Meshy3DCore core = new Meshy3DCore();
        core.replaceGeometry(
                new float[][]{
                        {0,0,0},{1,0,0},{2,0,0},
                        {0,1,0},{1,1,0},{2,1,0}
                },
                new int[][]{
                        {0,1,4,3},
                        {1,2,5,4}
                });
        return core;
    }

    @Test
    public void regionInsetSharesInnerVerticesAcrossAdjacentFaces() {
        Meshy3DCore core = twoQuadStrip();
        core.selectFace(0,false);
        core.selectFace(1,true);
        int beforeVertices = core.getVertexCount();

        core.insetSelected(0.2f,false);

        assertEquals("Two adjacent quads share two inner vertices at their common edge",
                beforeVertices + 6, core.getVertexCount());
        assertEquals("The region gets two inset caps and six outer boundary walls",
                8, core.getFaceCount());
        assertEquals(2, core.getSelectedCount());
    }

    @Test
    public void individualInsetKeepsPerFaceInnerVerticesSeparate() {
        Meshy3DCore core = twoQuadStrip();
        core.selectFace(0,false);
        core.selectFace(1,true);
        int beforeVertices = core.getVertexCount();

        core.insetSelectedIndividual(0.2f);

        assertEquals("Individual inset duplicates each quad's four corners",
                beforeVertices + 8, core.getVertexCount());
        assertEquals(10, core.getFaceCount());
    }

    @Test
    public void faceSelectionCanDriveEdgeBevel() {
        Meshy3DCore core = new Meshy3DCore();
        core.selectFace(0,false);
        int beforeVertices = core.getVertexCount();
        int beforeFaces = core.getFaceCount();

        core.bevelSelectedEdges(0.1f);

        assertTrue("Bevel should use the selected face's boundary edges",
                core.getVertexCount() > beforeVertices);
        assertTrue("Bevel should create bevel geometry",
                core.getFaceCount() > beforeFaces);
    }

    @Test
    public void bevelCanStartFromOneSelectedVertex() {
        Meshy3DCore core = new Meshy3DCore();
        core.setSelectMode(Meshy3DCore.SelectMode.VERTEX);
        core.selectVertex(0,false);
        int beforeVertices = core.getVertexCount();

        core.bevelSelectedEdges(0.1f,2);

        assertTrue("A single selected vertex should bevel its incident edges",
                core.getVertexCount() > beforeVertices);
    }

    @Test
    public void loopCutCanStartFromASelectedQuadFace() {
        Meshy3DCore core = twoQuadStrip();
        core.selectFace(0,false);
        int before = core.getFaceCount();

        core.loopCutSelected(0.5f);

        assertTrue("A selected quad face should provide a valid loop-cut seed",
                core.getFaceCount() > before);
    }

    @Test
    public void bevelSegmentsAddIntermediateRoundedRings() {
        Meshy3DCore oneSegment = new Meshy3DCore();
        oneSegment.selectFace(0,false);
        oneSegment.bevelSelectedEdges(0.1f,1);

        Meshy3DCore threeSegments = new Meshy3DCore();
        threeSegments.selectFace(0,false);
        threeSegments.bevelSelectedEdges(0.1f,3);

        assertTrue("Three bevel segments should create more bevel faces than one segment",
                threeSegments.getFaceCount() > oneSegment.getFaceCount());
    }

    @Test
    public void knifeSegmentSplitsCrossedVisibleQuad() {
        Meshy3DCore core = new Meshy3DCore();
        core.replaceGeometry(
                new float[][]{{0,0,0},{1,0,0},{1,1,0},{0,1,0}},
                new int[][]{{0,1,2,3}});
        int split = core.knifeCutProjectedSegment(
                new float[][]{{0,0},{1,0},{1,1},{0,1}},
                new boolean[]{true},
                -0.1f,0.5f,1.1f,0.5f);

        assertEquals(1, split);
        assertEquals(6, core.getVertexCount());
        assertEquals(2, core.getFaceCount());
    }

    @Test
    public void connectSplitsFaceBetweenOppositeSelectedVertices() {
        Meshy3DCore core = twoQuadStrip();
        core.setSelectMode(Meshy3DCore.SelectMode.VERTEX);
        core.selectVertex(0,false);
        core.selectVertex(4,true);
        int beforeFaces = core.getFaceCount();

        int connected = core.connectSelectedVertices();

        assertEquals(1, connected);
        assertEquals(beforeFaces + 1, core.getFaceCount());
    }

    @Test
    public void mergeByDistanceHandlesTransitiveClustersWithoutMergingUnselectedVertices() {
        Meshy3DCore core = new Meshy3DCore();
        core.replaceGeometry(
                new float[][]{
                        {0f,0f,0f},{0.09f,0f,0f},{0.18f,0f,0f},
                        {0.25f,0f,0f},{0f,1f,0f},{0.5f,1f,0f},{0.25f,1f,0f}
                },
                new int[][]{
                        {0,4,5},{1,5,4},{2,6,4},{3,6,5}
                });
        core.setSelectMode(Meshy3DCore.SelectMode.VERTEX);
        core.selectVertex(0,false);
        core.selectVertex(1,true);
        core.selectVertex(2,true);

        core.mergeSelectedByDistance(0.1f);

        assertEquals("Three vertices in a transitive proximity chain should become one",
                5, core.getVertexCount());
        assertEquals("The nearby but unselected vertex must remain independent",
                3, core.getFaceCount());
    }

    @Test
    public void knifeCanStartAndEndExactlyOnFaceBoundary() {
        Meshy3DCore core = new Meshy3DCore();
        core.replaceGeometry(
                new float[][]{{0,0,0},{1,0,0},{1,1,0},{0,1,0}},
                new int[][]{{0,1,2,3}});

        int split = core.knifeCutProjectedSegment(
                new float[][]{{0,0},{1,0},{1,1},{0,1}},
                new boolean[]{true},
                0f,0.5f,1f,0.5f);

        assertEquals(1, split);
        assertEquals(6, core.getVertexCount());
        assertEquals(2, core.getFaceCount());
    }

    @Test
    public void knifeSharesCutVerticesAcrossAdjacentFaces() {
        Meshy3DCore core = twoQuadStrip();
        int split = core.knifeCutProjectedSegment(
                new float[][]{
                        {0,0},{1,0},{2,0},{0,1},{1,1},{2,1}
                },
                new boolean[]{true,true},
                -0.1f,0.5f,2.1f,0.5f);

        assertEquals(2, split);
        assertEquals("The crossing on the shared edge must be a single shared vertex",
                9, core.getVertexCount());
        assertEquals(4, core.getFaceCount());
    }

    @Test
    public void knifeDoesNotCutHiddenFacesOrNonIntersectingFaces() {
        Meshy3DCore core = new Meshy3DCore();
        core.replaceGeometry(
                new float[][]{{0,0,0},{1,0,0},{1,1,0},{0,1,0}},
                new int[][]{{0,1,2,3}});
        int split = core.knifeCutProjectedSegment(
                new float[][]{{0,0},{1,0},{1,1},{0,1}},
                new boolean[]{false},
                -0.1f,0.5f,1.1f,0.5f);
        assertEquals(0, split);
        assertEquals(4, core.getVertexCount());
        assertEquals(1, core.getFaceCount());
    }

    @Test
    public void loopCutSplitsSelectedQuadEdgeLoop() {
        Meshy3DCore core = twoQuadStrip();
        Meshy3DCore.Edge edge = core.getEdges().get(0);
        core.selectEdge(0,false);
        int beforeFaces = core.getFaceCount();

        core.loopCutSelected(0.5f);

        assertTrue(core.getFaceCount() > beforeFaces);
    }
}
