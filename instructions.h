/* 
 * @copyright (c) 2008, Hedspi, Hanoi University of Technology
 * @author Huu-Duc Nguyen
 * @version 1.0
 */

#ifndef __INSTRUCTIONS_H__
#define __INSTRUCTIONS_H__

#include <stdio.h>

#define TRUE 1
#define FALSE 0
#define DC_VALUE 0
#define INT_SIZE 1
#define CHAR_SIZE 1
#define MAX_SYM_LEN 40
#define MAX_INSTRUCTION_LEN 128

typedef int WORD;

typedef enum{
  OP_LABEL,                                        // in ra "L1:" / "main:" / "INC:" ...
  OP_ADD, OP_SUB, OP_MUL, OP_DIV,                  // op rd, rs1, rs2
  OP_ADDI, OP_SLLI,                                // op rd, rs1, imm
  OP_LI, OP_LA, OP_MV, OP_NEG,                     // giả lệnh của RARS
  OP_LW, OP_SW,                                    // op r, imm(rs1)
  OP_BEQ, OP_BNE, OP_BLT, OP_BGE, OP_BGT, OP_BLE,  // op rs1, rs2, nhãn
  OP_J, OP_JAL, OP_RET, OP_ECALL                   // op
} OpCode;

typedef enum{
  R_ZERO, R_RA, R_SP, R_GP, R_FP,
  R_T0, R_T1, R_T2, R_T3, R_T4, R_T5, R_T6,
  R_A0, R_A1, R_A2, R_A3, R_A4, R_A5, R_A6, R_A7,
  R_S1, R_S2, R_S3, R_S4, R_S5, R_S6, R_S7, R_S8, R_S9, R_S10, R_S11,  // s0 chính là fp
  R_NONE // tham số khi không cần thanh ghi
} Register; 

struct Instruction_ {
  OpCode op;
  Register rd, rs1, rs2;
  int imm;
  char sym[MAX_SYM_LEN + 1];   /* tên nhãn, tên biến .data, hoặc chú thích */
};
typedef struct Instruction_ Instruction;
typedef int CodeAddress;

struct CodeBlock_ {
  Instruction* code;
  int codeCount;
  int maxCount;
};
typedef struct CodeBlock_ CodeBlock;

CodeBlock* createCodeBlock(int maxSize);
void freeCodeBlock(CodeBlock* codeBlock);
char* getRegisterName(Register regCode);
char* getOpName(OpCode op);

Instruction makeInstruction(OpCode op, Register rd,
                            Register rs1, Register rs2,
                            int imm, const char* sym);
Instruction* emitCode(CodeBlock* codeBlock, Instruction* instruction);
Instruction* emitR(CodeBlock* cb, OpCode op, Register rd,
                   Register rs1, Register rs2);
Instruction* emitI(CodeBlock* cb, OpCode op, Register rd,
                   Register rs1, int imm);
Instruction* emitLw(CodeBlock* cb, Register rd, int off, Register base);
Instruction* emitSw(CodeBlock* cb, Register src, int off, Register base);
Instruction* emitLi(CodeBlock* cb, Register rd, int imm);
Instruction* emitLa(CodeBlock* cb, Register rd, const char* name);
Instruction* emitMv(CodeBlock* cb, Register rd, Register rs);
Instruction* emitNeg(CodeBlock* cb, Register rd, Register rs);
Instruction* emitBranch(CodeBlock* cb, OpCode op, Register a,
                        Register b, const char* label);
Instruction* emitJ(CodeBlock* cb, const char* label);
Instruction* emitJal(CodeBlock* cb, const char* label);
Instruction* emitRet(CodeBlock* cb);
Instruction* emitEcall(CodeBlock* cb);
Instruction* emitLabel(CodeBlock* cb, const char* label);

void formatInstruction(Instruction* instruction, char* buffer);
void printInstruction(Instruction* instruction);
void printCodeBlock(CodeBlock* codeBlock);
void saveCode(CodeBlock* codeBlock, FILE* f);

#endif

