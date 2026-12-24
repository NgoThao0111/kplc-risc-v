/* 
 * @copyright (c) 2008, Hedspi, Hanoi University of Technology
 * @author Huu-Duc Nguyen
 * @version 1.0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "instructions.h"

#define MAX_BLOCK 50

CodeBlock* createCodeBlock(int maxCount) {
  CodeBlock* codeBlock = (CodeBlock*) malloc(sizeof(CodeBlock));

  codeBlock->code = (Instruction*) malloc(maxCount * sizeof(Instruction));
  codeBlock->codeCount = 0;
  codeBlock->maxCount = maxCount;
  return codeBlock;
}

void freeCodeBlock(CodeBlock* codeBlock) {
  free(codeBlock->code);
  free(codeBlock);
}

char* getRegisterName(Register regCode) {
  switch (regCode) {
    case R_ZERO: return "zero";
    case R_RA:   return "ra";
    case R_SP:   return "sp";
    case R_GP:   return "gp";
    case R_FP:   return "fp";
    case R_T0:   return "t0";
    case R_T1:   return "t1";
    case R_T2:   return "t2";
    case R_T3:   return "t3";
    case R_T4:   return "t4";
    case R_T5:   return "t5";
    case R_T6:   return "t6";
    case R_A0:   return "a0";
    case R_A1:   return "a1";
    case R_A2:   return "a2";
    case R_A3:   return "a3";
    case R_A4:   return "a4";
    case R_A5:   return "a5";
    case R_A6:   return "a6";
    case R_A7:   return "a7";
    case R_S1:   return "s1";
    case R_S2:   return "s2";
    case R_S3:   return "s3";
    case R_S4:   return "s4";
    case R_S5:   return "s5";
    case R_S6:   return "s6";
    case R_S7:   return "s7";
    case R_S8:   return "s8";
    case R_S9:   return "s9";
    case R_S10:  return "s10";
    case R_S11:  return "s11";
    case R_NONE: return "";
    default:     return "<unknown-register>";
  }
}

char* getOpName(OpCode op) {
  switch (op) {
    case OP_LABEL: return "label";
    case OP_ADD:   return "add";
    case OP_SUB:   return "sub";
    case OP_MUL:   return "mul";
    case OP_DIV:   return "div";
    case OP_ADDI:  return "addi";
    case OP_SLLI:  return "slli";
    case OP_LI:    return "li";
    case OP_LA:    return "la";
    case OP_MV:    return "mv";
    case OP_NEG:   return "neg";
    case OP_LW:    return "lw";
    case OP_SW:    return "sw";
    case OP_BEQ:   return "beq";
    case OP_BNE:   return "bne";
    case OP_BLT:   return "blt";
    case OP_BGE:   return "bge";
    case OP_BGT:   return "bgt";
    case OP_BLE:   return "ble";
    case OP_J:     return "j";
    case OP_JAL:   return "jal";
    case OP_RET:   return "ret";
    case OP_ECALL: return "ecall";
    default:       return "<unknown-op>";
  }
}

Instruction makeInstruction(OpCode op, Register rd, Register rs1, Register rs2, int imm, const char* sym) {
  Instruction in; 
  in.op = op; 
  in.rd = rd; 
  in.rs1 = rs1; 
  in.rs2 = rs2; 
  in.imm = imm;
  in.sym[0] = '\0'; 
  if (sym) strncpy(in.sym, sym, MAX_SYM_LEN);
  in.sym[MAX_SYM_LEN] = '\0';
  return in;
}

Instruction* emitCode(CodeBlock* codeBlock, Instruction* instruction) {
  if (codeBlock->codeCount >= codeBlock->maxCount) return NULL;
  codeBlock->code[codeBlock->codeCount] = *instruction;
  return &codeBlock->code[codeBlock->codeCount++];
}

Instruction* emitR(CodeBlock* cb, OpCode op, Register rd, Register rs1, Register rs2) { 
    Instruction in = makeInstruction(op, rd, rs1, rs2, 0, NULL); 
    return emitCode(cb, &in); 
}
Instruction* emitI(CodeBlock* cb, OpCode op, Register rd, Register rs1, int imm) { 
  Instruction in =  makeInstruction(op, rd, rs1, R_NONE, imm, NULL); 
  return emitCode(cb, &in); 
}

Instruction* emitLw(CodeBlock* cb, Register rd, int off, Register base) {
  Instruction in = makeInstruction(OP_LW, rd, base, R_NONE, off, NULL);
  return emitCode(cb, &in);
}

Instruction* emitSw(CodeBlock* cb, Register src, int off, Register base) {
  Instruction in = makeInstruction(OP_SW, src, base, R_NONE, off, NULL);
  return emitCode(cb, &in);
}

Instruction* emitLi(CodeBlock* cb, Register rd, int imm) {
  Instruction in = makeInstruction(OP_LI, rd, R_NONE, R_NONE, imm, NULL);
  return emitCode(cb, &in);
}

Instruction* emitLa(CodeBlock* cb, Register rd, const char* name) {
  Instruction in = makeInstruction(OP_LA, rd, R_NONE, R_NONE, 0, name);
  return emitCode(cb, &in);
}

Instruction* emitMv(CodeBlock* cb, Register rd, Register rs) {
  Instruction in = makeInstruction(OP_MV, rd, rs, R_NONE, 0, NULL);
  return emitCode(cb, &in);
}

Instruction* emitNeg(CodeBlock* cb, Register rd, Register rs) {
  Instruction in = makeInstruction(OP_NEG, rd, rs, R_NONE, 0, NULL);
  return emitCode(cb, &in);
}

Instruction* emitBranch(CodeBlock* cb, OpCode op, Register a, Register b, const char* label) {
  Instruction in = makeInstruction(op, R_NONE, a, b, 0, label);
  return emitCode(cb, &in);
}

Instruction* emitJ(CodeBlock* cb, const char* label) {
  Instruction in = makeInstruction(OP_J, R_NONE, R_NONE, R_NONE, 0, label);
  return emitCode(cb, &in);
}

Instruction* emitJal(CodeBlock* cb, const char* label) {
  Instruction in = makeInstruction(OP_JAL, R_NONE, R_NONE, R_NONE, 0, label);
  return emitCode(cb, &in);
}

Instruction* emitRet(CodeBlock* cb) {
  Instruction in = makeInstruction(OP_RET, R_NONE, R_NONE, R_NONE, 0, NULL);
  return emitCode(cb, &in);
}

Instruction* emitEcall(CodeBlock* cb) {
  Instruction in = makeInstruction(OP_ECALL, R_NONE, R_NONE, R_NONE, 0, NULL);
  return emitCode(cb, &in);
}

Instruction* emitLabel(CodeBlock* cb, const char* label) {
  Instruction in = makeInstruction(OP_LABEL, R_NONE, R_NONE, R_NONE, 0, label);
  return emitCode(cb, &in);
}

void formatInstruction(Instruction* in, char* buffer) {
  const char* opName;

  if (buffer == NULL) return;
  if (in == NULL) {
    buffer[0] = '\0';
    return;
  }

  opName = getOpName(in->op);
  switch (in->op) {
    case OP_LABEL:
      sprintf(buffer, "%s:", in->sym);
      break;

    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_DIV:
      sprintf(buffer, "    %s %s, %s, %s", opName,
              getRegisterName(in->rd), getRegisterName(in->rs1),
              getRegisterName(in->rs2));
      break;

    case OP_ADDI:
    case OP_SLLI:
      sprintf(buffer, "    %s %s, %s, %d", opName,
              getRegisterName(in->rd), getRegisterName(in->rs1), in->imm);
      break;

    case OP_LW:
    case OP_SW:
      sprintf(buffer, "    %s %s, %d(%s)", opName,
              getRegisterName(in->rd), in->imm, getRegisterName(in->rs1));
      break;

    case OP_LI:
      sprintf(buffer, "    li %s, %d", getRegisterName(in->rd), in->imm);
      break;

    case OP_LA:
      sprintf(buffer, "    la %s, %s", getRegisterName(in->rd), in->sym);
      break;

    case OP_MV:
    case OP_NEG:
      sprintf(buffer, "    %s %s, %s", opName,
              getRegisterName(in->rd), getRegisterName(in->rs1));
      break;

    case OP_BEQ:
    case OP_BNE:
    case OP_BLT:
    case OP_BGE:
    case OP_BGT:
    case OP_BLE:
      sprintf(buffer, "    %s %s, %s, %s", opName,
              getRegisterName(in->rs1), getRegisterName(in->rs2), in->sym);
      break;

    case OP_J:
    case OP_JAL:
      sprintf(buffer, "    %s %s", opName, in->sym);
      break;

    case OP_RET:
    case OP_ECALL:
      sprintf(buffer, "    %s", opName);
      break;

    default:
      sprintf(buffer, "    %s", opName);
      break;
  }
}

void printCodeBlock(CodeBlock* codeBlock) {
  int i;
  char buffer[MAX_INSTRUCTION_LEN];
  if (codeBlock == NULL) return;
  for (i = 0; i < codeBlock->codeCount; i++) {
    formatInstruction(&codeBlock->code[i], buffer);
    printf("%s\n", buffer);
  }
}

void saveCode(CodeBlock* codeBlock, FILE* f) {
  int i;
  char buffer[MAX_INSTRUCTION_LEN];
  if (codeBlock == NULL || f == NULL) return;
  for (i = 0; i < codeBlock->codeCount; i++) {
    formatInstruction(&codeBlock->code[i], buffer);
    fprintf(f, "%s\n", buffer);
  }
}
