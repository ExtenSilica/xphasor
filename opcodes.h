/* GENERATED from opcodes.json - Xphasor 0.1.0 encodings (CUSTOM-0, R-type, funct7 = 0000010) */
#ifndef XPHASOR_OPCODES_H
#define XPHASOR_OPCODES_H
#define XPHS_OPCODE_CUSTOM0 0x0Bu
#define XPHS_FUNCT7         0x02u
#define XPHS_FUNCT3_PUSH    0x0u
#define XPHS_FUNCT3_TICK    0x1u
#define XPHS_FUNCT3_RD      0x2u
#define XPHS_FUNCT3_SYNC    0x3u
/* instruction word for rd, rs1, rs2 */
#define XPHS_INSN(f3, rd, rs1, rs2) \
  ((XPHS_FUNCT7 << 25) | ((rs2) << 20) | ((rs1) << 15) | ((f3) << 12) | ((rd) << 7) | XPHS_OPCODE_CUSTOM0)
#endif
