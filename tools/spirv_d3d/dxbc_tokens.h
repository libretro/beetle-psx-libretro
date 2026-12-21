/* dxbc_tokens.h: Shader Model 5 token values (the D3D11 tokenized
 * program format), as far as spirv_dxbc uses them. C89. */

#ifndef DXBC_TOKENS_H
#define DXBC_TOKENS_H

/* Program types (version token bits 16..31). */
#define SM_PS 0
#define SM_VS 1
#define SM_CS 5

/* Opcodes. */
#define OPC_ADD 0
#define OPC_AND 1
#define OPC_BREAK 2
#define OPC_BREAKC 3
#define OPC_CASE 6
#define OPC_CONTINUE 7
#define OPC_CONTINUEC 8
#define OPC_DEFAULT 10
#define OPC_DERIV_RTX 11
#define OPC_DERIV_RTY 12
#define OPC_DISCARD 13
#define OPC_DIV 14
#define OPC_DP2 15
#define OPC_DP3 16
#define OPC_DP4 17
#define OPC_ELSE 18
#define OPC_ENDIF 21
#define OPC_ENDLOOP 22
#define OPC_ENDSWITCH 23
#define OPC_EQ 24
#define OPC_EXP 25
#define OPC_FRC 26
#define OPC_FTOI 27
#define OPC_FTOU 28
#define OPC_GE 29
#define OPC_IADD 30
#define OPC_IF 31
#define OPC_IEQ 32
#define OPC_IGE 33
#define OPC_ILT 34
#define OPC_IMAD 35
#define OPC_IMAX 36
#define OPC_IMIN 37
#define OPC_IMUL 38
#define OPC_INE 39
#define OPC_INEG 40
#define OPC_ISHL 41
#define OPC_ISHR 42
#define OPC_ITOF 43
#define OPC_LD 45
#define OPC_LD_MS 46
#define OPC_LOG 47
#define OPC_LOOP 48
#define OPC_LT 49
#define OPC_MAD 50
#define OPC_MIN 51
#define OPC_MAX 52
#define OPC_CUSTOMDATA 53
#define OPC_MOV 54
#define OPC_MOVC 55
#define OPC_MUL 56
#define OPC_NE 57
#define OPC_NOT 59
#define OPC_OR 60
#define OPC_RESINFO 61
#define OPC_RET 62
#define OPC_ROUND_NE 64
#define OPC_ROUND_NI 65
#define OPC_ROUND_PI 66
#define OPC_ROUND_Z 67
#define OPC_RSQ 68
#define OPC_SAMPLE 69
#define OPC_SAMPLE_L 72
#define OPC_SAMPLE_D 73
#define OPC_SAMPLE_B 74
#define OPC_SQRT 75
#define OPC_SWITCH 76
#define OPC_SINCOS 77
#define OPC_UDIV 78
#define OPC_ULT 79
#define OPC_UGE 80
#define OPC_UMAX 83
#define OPC_UMIN 84
#define OPC_USHR 85
#define OPC_UTOF 86
#define OPC_XOR 87
#define OPC_DCL_RESOURCE 88
#define OPC_DCL_CONSTANT_BUFFER 89
#define OPC_DCL_SAMPLER 90
#define OPC_DCL_INPUT 95
#define OPC_DCL_INPUT_SGV 96
#define OPC_DCL_INPUT_SIV 97
#define OPC_DCL_INPUT_PS 98
#define OPC_DCL_INPUT_PS_SGV 99
#define OPC_DCL_INPUT_PS_SIV 100
#define OPC_DCL_OUTPUT 101
#define OPC_DCL_OUTPUT_SIV 103
#define OPC_DCL_TEMPS 104
#define OPC_DCL_INDEXABLE_TEMP 105
#define OPC_DCL_GLOBAL_FLAGS 106
#define OPC_LOD 108
#define OPC_SAMPLE_INFO 111
#define OPC_F32TOF16 130
#define OPC_F16TOF32 131
#define OPC_DCL_THREAD_GROUP 155
#define OPC_DCL_UAV_TYPED 156
#define OPC_DCL_UAV_RAW 157
#define OPC_DCL_TGSM_STRUCTURED 160
#define OPC_LD_UAV_TYPED 163
#define OPC_STORE_UAV_TYPED 164
#define OPC_LD_RAW 165
#define OPC_STORE_RAW 166
#define OPC_LD_STRUCTURED 167
#define OPC_STORE_STRUCTURED 168
#define OPC_SYNC 190

/* Operand types. */
#define OT_TEMP 0
#define OT_INPUT 1
#define OT_OUTPUT 2
#define OT_INDEXABLE_TEMP 3
#define OT_IMM32 4
#define OT_SAMPLER 6
#define OT_RESOURCE 7
#define OT_CB 8
#define OT_NULL 13
#define OT_UAV 30
#define OT_TGSM 31
#define OT_THREAD_ID 32
#define OT_THREAD_GROUP_ID 33
#define OT_THREAD_ID_IN_GROUP 34
#define OT_THREAD_ID_IN_GROUP_FLAT 36

/* Resource dimensions. */
#define RD_BUFFER 1
#define RD_TEXTURE2D 3
#define RD_TEXTURE2DMS 4
#define RD_TEXTURE3D 5

/* Return / component types. */
#define RT_UNORM 1
#define RT_SINT 3
#define RT_UINT 4
#define RT_FLOAT 5

/* Interpolation modes. */
#define IM_CONSTANT 1
#define IM_LINEAR 2
#define IM_LINEAR_CENTROID 3
#define IM_NOPERSPECTIVE 4
#define IM_NOPERSPECTIVE_CENTROID 5
#define IM_LINEAR_SAMPLE 6
#define IM_NOPERSPECTIVE_SAMPLE 7

/* System value names. */
#define SN_POSITION 1
#define SN_SAMPLE_INDEX 10

/* Instruction controls. */
#define CTL_SATURATE (1u << 13)
#define CTL_TEST_NONZERO (1u << 18)
#define CTL_PRECISE_SHIFT 19
#define SYNC_THREADS (1u << 11)
#define SYNC_TGSM (1u << 12)
#define SYNC_UAV_GROUP (1u << 13)
#define SYNC_UAV_GLOBAL (1u << 14)
#define GF_REFACTORING_ALLOWED (1u << 11)

#endif
