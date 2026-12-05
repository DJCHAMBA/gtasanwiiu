; Vertex shader of the DS geometry engine emulation (render/gx2).
; The CPU already did what the DS geometry engine does (matrix stack,
; lighting, texture matrix), so this only passes the results through:
;   attr 0 -> R1 aPosition  clip-space position (x, y, z, w)
;   attr 1 -> R2 aColour    vertex colour after DS lighting (RGBA 0..1)
;   attr 2 -> R3 aTexFog    (u, v) normalised texcoord, z = fog density 0..1
; $MODE = "UniformRegister"
; $ATTRIB_VARS[0].name = "aPosition"
; $ATTRIB_VARS[0].type = "Float4"
; $ATTRIB_VARS[0].location = 0
; $ATTRIB_VARS[1].name = "aColour"
; $ATTRIB_VARS[1].type = "Float4"
; $ATTRIB_VARS[1].location = 1
; $ATTRIB_VARS[2].name = "aTexFog"
; $ATTRIB_VARS[2].type = "Float4"
; $ATTRIB_VARS[2].location = 2
; $SQ_PGM_RESOURCES_VS.NUM_GPRS = 4
; $SQ_PGM_RESOURCES_VS.STACK_SIZE = 1
; $NUM_SPI_VS_OUT_ID = 1
; $SPI_VS_OUT_ID[0].SEMANTIC_0 = 0
; $SPI_VS_OUT_ID[0].SEMANTIC_1 = 1
; $SPI_VS_OUT_CONFIG.VS_EXPORT_COUNT = 1
; $SQ_VTX_SEMANTIC_CLEAR.CLEAR = 0xFFFFFFF8
; $NUM_SQ_VTX_SEMANTIC = 3
; $SQ_VTX_SEMANTIC[0].SEMANTIC_ID = 0
; $SQ_VTX_SEMANTIC[1].SEMANTIC_ID = 1
; $SQ_VTX_SEMANTIC[2].SEMANTIC_ID = 2
; $VGT_VERTEX_REUSE_BLOCK_CNTL.VTX_REUSE_DEPTH = 14
; $VGT_HOS_REUSE_DEPTH.REUSE_DEPTH = 16

00 CALL_FS NO_BARRIER
01 EXP_DONE: POS0, R1.xyzw
02 EXP: PARAM0, R2.xyzw NO_BARRIER
03 EXP_DONE: PARAM1, R3.xyzw NO_BARRIER
END_OF_PROGRAM
