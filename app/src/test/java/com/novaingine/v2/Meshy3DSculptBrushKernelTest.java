package com.novaingine.v2;

import org.junit.Test;
import static org.junit.Assert.*;

public class Meshy3DSculptBrushKernelTest {
    private static boolean moved(float[] a,float[] b) {
        return Math.abs(a[0]-b[0])+Math.abs(a[1]-b[1])+Math.abs(a[2]-b[2])>1.0e-7f;
    }

    private static boolean apply(int brush,float[] position,float[] mask,boolean boundary) {
        float[] normal={0f,0f,1f};
        float[] average={0.12f,0.07f,0.18f};
        float[] planePoint=brush==21?new float[]{0f,0f,1f}:new float[]{0f,0f,0f};
        float[] planeNormal={0f,0f,1f};
        float[] drag={0.16f,0.09f,0.02f};
        float[] toward={-0.08f,0.10f,0f};
        float[] radial={0.08f,-0.10f,0f};
        return Meshy3DSculptBrushKernel.apply(brush,position,normal,average,6,
                planePoint,planeNormal,drag,toward,radial,12f,-15f,19f,50f,1f,
                11f,-5f,.24f,.62f,1f,boundary,mask,0);
    }

    @Test
    public void everyBrushHasARealGeometryOrMaskOperation() {
        for(int brush=0;brush<Meshy3DSculptBrushKernel.BRUSH_COUNT;brush++) {
            float[] position={0.30f,0.22f,0.55f};
            float[] before=position.clone();
            float[] mask={0.25f};
            float beforeMask=mask[0];
            boolean changed=apply(brush,position,mask,true);
            if(brush==7||brush==11) {
                assertTrue("Brush "+brush+" must change mask weights",changed);
                assertEquals("Mask brushes must not deform geometry",0f,
                        Math.abs(position[0]-before[0])+Math.abs(position[1]-before[1])
                                +Math.abs(position[2]-before[2]),1.0e-7f);
                assertNotEquals("Mask brush must update mask data",beforeMask,mask[0],1.0e-7f);
            } else {
                assertTrue("Brush "+brush+" must change mesh geometry",changed);
                assertTrue("Brush "+brush+" must produce measurable vertex movement",
                        moved(before,position));
            }
        }
    }

    @Test
    public void maskProtectionDoesNotChangeGeometry() {
        float[] position={0.1f,0.2f,0.3f};
        float[] before=position.clone();
        float[] mask={0f};
        assertTrue(apply(7,position,mask,false));
        assertEquals(0f,Math.abs(position[0]-before[0])+Math.abs(position[1]-before[1])
                +Math.abs(position[2]-before[2]),1.0e-7f);
        assertTrue(mask[0]>0f);
    }

    @Test
    public void boundaryBrushIgnoresInteriorVertices() {
        float[] position={0.3f,0.2f,0.5f};
        float[] before=position.clone();
        float[] mask={0f};
        assertFalse(apply(18,position,mask,false));
        assertArrayEquals(before,position,1.0e-7f);
    }

    @Test
    public void grabAndNudgeUseDifferentMotionConstraints() {
        float[] grab={0.3f,0.2f,0.5f};
        float[] nudge={0.3f,0.2f,0.5f};
        float[] maskA={0f},maskB={0f};
        apply(2,grab,maskA,false);
        apply(23,nudge,maskB,false);
        assertNotEquals("Nudge should remove the normal component of the drag",
                grab[2],nudge[2],1.0e-6f);
    }
}
