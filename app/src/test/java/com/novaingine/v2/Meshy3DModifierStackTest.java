package com.novaingine.v2;

import org.junit.Test;

import static org.junit.Assert.*;

public class Meshy3DModifierStackTest {

    @Test
    public void evaluatedMirrorModifierDoesNotMutateSourceMesh() {
        Meshy3DObjectScene scene = new Meshy3DObjectScene();
        Meshy3DObjectScene.Object3D object =
                scene.createMeshObject("Cube", new Meshy3DCore());
        int sourceVertices = object.mesh.getVertexCount();
        int sourceFaces = object.mesh.getFaceCount();

        scene.addModifier(object.id, "MIRROR");
        Meshy3DCore evaluated = Meshy3DModifierEvaluator.evaluate(object);

        assertEquals(sourceVertices, object.mesh.getVertexCount());
        assertEquals(sourceFaces, object.mesh.getFaceCount());
        assertEquals(sourceVertices * 2, evaluated.getVertexCount());
        assertEquals(sourceFaces * 2, evaluated.getFaceCount());
    }

    @Test
    public void modifierEnableAndStackOrderingAreEditable() {
        Meshy3DObjectScene scene = new Meshy3DObjectScene();
        Meshy3DObjectScene.Object3D object =
                scene.createMeshObject("Cube", new Meshy3DCore());
        Meshy3DObjectScene.Modifier3D mirror =
                scene.addModifier(object.id, "MIRROR");
        Meshy3DObjectScene.Modifier3D array =
                scene.addModifier(object.id, "ARRAY");

        scene.setModifierEnabled(object.id, mirror.id, false);
        scene.moveModifier(object.id, mirror.id, 1);

        assertEquals(array.id, scene.getModifiers(object.id).get(0).id);
        assertEquals(mirror.id, scene.getModifiers(object.id).get(1).id);
        assertFalse(mirror.enabled);
    }

    @Test
    public void bevelModifierUsesEditableSegmentParameter() {
        Meshy3DObjectScene scene = new Meshy3DObjectScene();
        Meshy3DObjectScene.Object3D object =
                scene.createMeshObject("Cube", new Meshy3DCore());
        Meshy3DObjectScene.Modifier3D bevel =
                scene.addModifier(object.id, "BEVEL");
        int sourceFaces = object.mesh.getFaceCount();

        scene.setModifierParameters(object.id, bevel.id, 0, 2, 3,
                0.1f, 0, 0, 0);
        Meshy3DCore evaluated = Meshy3DModifierEvaluator.evaluate(object);

        assertEquals("Modifier evaluation must leave the editable source untouched",
                sourceFaces, object.mesh.getFaceCount());
        assertTrue("A three-segment bevel modifier should add bevel rings",
                evaluated.getFaceCount() > sourceFaces);
    }

    @Test
    public void modifierParametersRejectUnsafeValues() {
        Meshy3DObjectScene scene = new Meshy3DObjectScene();
        Meshy3DObjectScene.Object3D object =
                scene.createMeshObject("Cube", new Meshy3DCore());
        Meshy3DObjectScene.Modifier3D bevel =
                scene.addModifier(object.id, "BEVEL");

        try {
            scene.setModifierParameters(object.id, bevel.id, 0, 2, 1,
                    0.9f, 0, 0, 0);
            fail("Bevel width outside the supported range should be rejected");
        } catch (IllegalArgumentException expected) {
            assertTrue(expected.getMessage().contains("Bevel width"));
        }
    }
}
