package com.novaingine.v2;

import org.junit.Test;

import static org.junit.Assert.*;

public class Meshy3DCoreSelectionTest {

    @Test
    public void faceVertexEdgeModeChangesPreserveTheSameComponentRegion() {
        Meshy3DCore core = new Meshy3DCore();

        core.selectFace(0, false);
        assertEquals(1, core.getSelectedCount());

        core.setSelectMode(Meshy3DCore.SelectMode.VERTEX);
        assertEquals("One quad face should convert to its four corner vertices",
                4, core.getSelectedCount());

        core.setSelectMode(Meshy3DCore.SelectMode.EDGE);
        assertEquals("The four selected corners should convert to the face boundary",
                4, core.getSelectedCount());

        core.setSelectMode(Meshy3DCore.SelectMode.FACE);
        assertEquals("The four boundary edges should convert back to the same face",
                1, core.getSelectedCount());
    }

    @Test
    public void selectingAVertexDoesNotImplicitlySelectAdjacentEdges() {
        Meshy3DCore core = new Meshy3DCore();
        core.setSelectMode(Meshy3DCore.SelectMode.VERTEX);

        core.selectVertex(0, false);

        assertEquals(1, core.getSelectedCount());
        for (int i = 0; i < core.getEdges().size(); i++) {
            assertFalse("Vertex selection must not mark connected edges selected",
                    core.isEdgeSelected(i));
        }
    }

    @Test
    public void additiveFaceSelectionKeepsBothFacesSelected() {
        Meshy3DCore core = new Meshy3DCore();

        core.selectFace(0, false);
        core.selectFace(1, true);

        assertEquals(2, core.getSelectedCount());
        assertTrue(core.isFaceSelected(0));
        assertTrue(core.isFaceSelected(1));
    }

    @Test
    public void switchingModesWithNoSelectionDoesNotInventSelection() {
        Meshy3DCore core = new Meshy3DCore();

        core.setSelectMode(Meshy3DCore.SelectMode.VERTEX);
        assertEquals(0, core.getSelectedCount());
        core.setSelectMode(Meshy3DCore.SelectMode.EDGE);
        assertEquals(0, core.getSelectedCount());
        core.setSelectMode(Meshy3DCore.SelectMode.FACE);
        assertEquals(0, core.getSelectedCount());
    }
}
