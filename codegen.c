/*
 * @copyright (c) 2008, Hedspi, Hanoi University of Technology
 * @author Huu-Duc Nguyen
 * @version 1.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "reader.h"
#include "codegen.h"

#define CODE_SIZE 10000
#define MAX_GLOBALS 500
extern SymTab* symtab;

extern Object* readiFunction;
extern Object* readcFunction;
extern Object* writeiProcedure;
extern Object* writecProcedure;
extern Object* writelnProcedure;

/* codeBlock la khoi ma dang sinh: mainCodeBlock (than chuong trinh chinh)
   hoac subCodeBlock (cac thu tuc, ham). RARS chay tu lenh dau tien cua .text
   nen than chuong trinh chinh duoc in truoc, cac thu tuc in sau. */
CodeBlock* codeBlock;
CodeBlock* mainCodeBlock;
CodeBlock* subCodeBlock;

/* Bien toan cuc dat trong .data */
struct GlobalVariable_ {
  char name[MAX_IDENT_LEN + 1];
  int size;      /* so tu */
  int isArray;
};
static struct GlobalVariable_ globals[MAX_GLOBALS];
static int globalCount = 0;

/* t0..t6 dung nhu mot ngan xep: top la so thanh ghi dang dung */
static Register tempRegs[NUM_TEMP_REGISTERS] = { R_T0, R_T1, R_T2, R_T3, R_T4, R_T5, R_T6 };
static Register argRegs[MAX_ARGUMENTS] = { R_A0, R_A1, R_A2, R_A3, R_A4, R_A5, R_A6, R_A7 };
static int top = 0;

/* Dieu kien dang cho: genEQ, genNE, ... ghi lai, genFJ sinh lenh nhanh */
static OpCode pendingBranch = OP_BEQ;
static Register condLeft = R_ZERO;
static Register condRight = R_ZERO;

static int labelCount = 0;

static void codegenError(const char* msg) {
  printf("Code generation error: %s\n", msg);
  exit(0);
}

static Register pushReg(void) {
  if (top >= NUM_TEMP_REGISTERS)
    codegenError("expression too complex (out of temporary registers t0-t6)");
  return tempRegs[top++];
}

static Register popReg(void) {
  if (top <= 0)
    codegenError("temporary register stack underflow");
  return tempRegs[--top];
}

static Register topReg(void) {
  if (top <= 0)
    codegenError("temporary register stack underflow");
  return tempRegs[top - 1];
}

static void makeLabelName(CodeAddress label, char* buffer) {
  sprintf(buffer, "L%d", label);
}

static int isGlobalScope(Scope* scope) {
  return scope->outer == NULL;
}

static void checkLevel(int level) {
  if (level != 0)
    codegenError("access to local variables of an outer procedure (static link) is not supported");
}

/* offset (byte, so voi fp) cua mot doi tuong chiem 'size' tu bat dau tu tu localOffset.
   Phan tu dau cua mang nam o dia chi thap nhat. */
static int frameOffset(int localOffset, int size) {
  return -WORD_BYTES * (localOffset + size);
}

static int returnValueOffset(Object* func) {
  return -WORD_BYTES * (FUNCTION_FRAME_SIZE(func) + 1);
}

static int frameBytes(Object* owner) {
  int words = owner->kind == OBJ_FUNCTION ? FUNCTION_FRAME_SIZE(owner) + 1
                                          : PROCEDURE_FRAME_SIZE(owner);
  return (words * WORD_BYTES + 15) / 16 * 16;
}

static Instruction* lastInstruction(void) {
  if (codeBlock->codeCount == 0) return NULL;
  return &codeBlock->code[codeBlock->codeCount - 1];
}

static void deleteInstruction(int index) {
  int i;
  for (i = index; i < codeBlock->codeCount - 1; i++)
    codeBlock->code[i] = codeBlock->code[i + 1];
  codeBlock->codeCount--;
}

static int writesRd(OpCode op) {
  switch (op) {
  case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV:
  case OP_ADDI: case OP_SLLI:
  case OP_LI: case OP_LA: case OP_MV: case OP_NEG:
  case OP_LW:
    return 1;
  default:
    return 0;
  }
}

static void genBinary(OpCode op) {
  Register r2 = popReg();
  Register r1 = topReg();
  emitR(codeBlock, op, r1, r1, r2);
}

static void genCompare(OpCode falseBranch) {
  condRight = popReg();
  condLeft = popReg();
  pendingBranch = falseBranch;
}

/* Cat cac thanh ghi t dang dung vao ngan xep truoc jal */
static int genSaveTemps(void) {
  int i, n = top;
  if (n > 0) {
    emitI(codeBlock, OP_ADDI, R_SP, R_SP, -WORD_BYTES * n);
    for (i = 0; i < n; i++)
      emitSW(codeBlock, tempRegs[i], WORD_BYTES * i, R_SP);
  }
  return n;
}

static void genRestoreTemps(int n) {
  int i;
  if (n > 0) {
    for (i = 0; i < n; i++)
      emitLW(codeBlock, tempRegs[i], WORD_BYTES * i, R_SP);
    emitI(codeBlock, OP_ADDI, R_SP, R_SP, WORD_BYTES * n);
  }
}

static void genCallLabel(const char* name) {
  int saved = genSaveTemps();
  emitJal(codeBlock, name);
  genRestoreTemps(saved);
}

int computeNestedLevel(Scope* scope) {
  int level = 0;
  Scope* tmp = symtab->currentScope;
  while (tmp != scope) {
    tmp = tmp->outer;
    level ++;
  }
  return level;
}

void genVariableAddress(Object* var) {
  if (isGlobalScope(VARIABLE_SCOPE(var))) {
    emitLa(codeBlock, pushReg(), var->name);
  } else {
    int level = computeNestedLevel(VARIABLE_SCOPE(var));
    int offset = frameOffset(VARIABLE_OFFSET(var), sizeOfType(var->varAttrs->type));
    genLA(level, offset);
  }
}

void genVariableValue(Object* var) {
  if (isGlobalScope(VARIABLE_SCOPE(var))) {
    Register r = pushReg();
    emitLa(codeBlock, r, var->name);
    emitLW(codeBlock, r, 0, r);
  } else {
    int level = computeNestedLevel(VARIABLE_SCOPE(var));
    int offset = frameOffset(VARIABLE_OFFSET(var), sizeOfType(var->varAttrs->type));
    genLV(level, offset);
  }
}

void genParameterAddress(Object* param) {
  int level = computeNestedLevel(PARAMETER_SCOPE(param));
  int offset = frameOffset(PARAMETER_OFFSET(param), 1);
  genLA(level, offset);
}

void genParameterValue(Object* param) {
  int level = computeNestedLevel(PARAMETER_SCOPE(param));
  int offset = frameOffset(PARAMETER_OFFSET(param), 1);
  genLV(level, offset);
}

void genReturnValueAddress(Object* func) {
  int level = computeNestedLevel(FUNCTION_SCOPE(func));
  int offset = returnValueOffset(func);
  genLA(level, offset);
}

void genReturnValueValue(Object* func) {
  int level = computeNestedLevel(FUNCTION_SCOPE(func));
  int offset = returnValueOffset(func);
  genLV(level, offset);
}

/* Tham so cua WRITEI/WRITEC da duoc genPassArguments dua vao a0 */
void genPredefinedProcedureCall(Object* proc) {
  if (proc == writeiProcedure)
    genWRI();
  else if (proc == writecProcedure)
    genWRC();
  else if (proc == writelnProcedure)
    genWLN();
}

void genProcedureCall(Object* proc) {
  genCallLabel(proc->name);
}

void genPredefinedFunctionCall(Object* func) {
  if (func == readiFunction)
    genRI();
  else if (func == readcFunction)
    genRC();
}

/* Ham tra gia tri qua a0, dua vao dinh ngan xep thanh ghi t */
void genFunctionCall(Object* func) {
  genCallLabel(func->name);
  emitMv(codeBlock, pushReg(), R_A0);
}

void genLi(Register rd, int v) {
  emitLi(codeBlock, rd, v);
}

void genEcall(void) {
  emitEcall(codeBlock);
}

void genLabel(const char* l) {
  emitLabel(codeBlock, l);
}

void genSyscall(int v) {
  genLi(R_A7, v);
  genEcall();
}

/* ------------------------------------------------------------------ */

/* Ghi nhan bien toan cuc de sinh .data (bien cuc bo nam tren khung) */
void genVariableDecl(Object* var) {
  if (!isGlobalScope(VARIABLE_SCOPE(var))) return;
  if (globalCount >= MAX_GLOBALS)
    codegenError("too many global variables");
  strncpy(globals[globalCount].name, var->name, MAX_IDENT_LEN);
  globals[globalCount].name[MAX_IDENT_LEN] = '\0';
  globals[globalCount].size = sizeOfType(var->varAttrs->type);
  globals[globalCount].isArray = (var->varAttrs->type->typeClass == TP_ARRAY);
  globalCount++;
}

/* Nhan va prologue cua chuong trinh chinh / thu tuc / ham */
void genPrologue(Object* owner) {
  ObjectNode* node;
  int size, i;

  top = 0;
  if (owner->kind == OBJ_PROGRAM) {
    codeBlock = mainCodeBlock;
    genLabel("main");
    emitMv(codeBlock, R_FP, R_SP);
    return;
  }

  codeBlock = subCodeBlock;
  genLabel(owner->name);
  size = frameBytes(owner);
  emitI(codeBlock, OP_ADDI, R_SP, R_SP, -size);
  emitSW(codeBlock, R_RA, size + RETURN_ADDRESS_OFFSET, R_SP);
  emitSW(codeBlock, R_FP, size + DYNAMIC_LINK_OFFSET, R_SP);
  emitI(codeBlock, OP_ADDI, R_FP, R_SP, size);

  node = owner->kind == OBJ_FUNCTION ? owner->funcAttrs->paramList
                                     : owner->procAttrs->paramList;
  for (i = 0; node != NULL; node = node->next, i++) {
    if (i >= MAX_ARGUMENTS)
      codegenError("too many parameters (at most 8)");
    emitSW(codeBlock, argRegs[i], frameOffset(PARAMETER_OFFSET(node->object), 1), R_FP);
  }
}

/* Dua dia chi cua mot ve trai (bien don, tham so, ten ham) len ngan xep */
void genLValueAddress(Object* obj) {
  switch (obj->kind) {
  case OBJ_VARIABLE:
    genVariableAddress(obj);
    break;
  case OBJ_PARAMETER:
    if (obj->paramAttrs->kind == PARAM_VALUE)
      genParameterAddress(obj);
    else genParameterValue(obj);
    break;
  case OBJ_FUNCTION:
    genReturnValueAddress(obj);
    break;
  default:
    break;
  }
}

/* Dua gia tri cua mot ve trai len ngan xep */
void genLValueValue(Object* obj) {
  switch (obj->kind) {
  case OBJ_VARIABLE:
    genVariableValue(obj);
    break;
  case OBJ_PARAMETER:
    genParameterValue(obj);
    if (obj->paramAttrs->kind == PARAM_REFERENCE)
      genLI();
    break;
  case OBJ_FUNCTION:
    genReturnValueValue(obj);
    break;
  default:
    break;
  }
}

/* Phep gan. obj == NULL: dia chi da nam duoi gia tri tren ngan xep (phan tu mang).
   obj != NULL: gia tri o dinh ngan xep, ghi thang vao obj. */
void genAssignment(Object* obj) {
  Instruction* last = lastInstruction();
  Register src, addr;
  int level;

  /* gia tri vua lay tu a0 (READI, READC, loi goi ham): ghi thang a0 */
  if (top > 0 && last != NULL && last->op == OP_MV &&
      last->rd == topReg() && last->rs1 == R_A0) {
    codeBlock->codeCount--;
    top--;
    src = R_A0;
  } else src = topReg();   /* chua giai phong: con dung khi tinh dia chi */

  if (obj == NULL) {
    if (src != R_A0) popReg();
    addr = popReg();
    emitSW(codeBlock, src, 0, addr);
    return;
  }

  switch (obj->kind) {
  case OBJ_VARIABLE:
    if (isGlobalScope(VARIABLE_SCOPE(obj))) {
      addr = pushReg();
      emitLa(codeBlock, addr, obj->name);
      emitSW(codeBlock, src, 0, addr);
      popReg();
    } else {
      level = computeNestedLevel(VARIABLE_SCOPE(obj));
      checkLevel(level);
      emitSW(codeBlock, src, frameOffset(VARIABLE_OFFSET(obj), 1), R_FP);
    }
    break;
  case OBJ_PARAMETER:
    level = computeNestedLevel(PARAMETER_SCOPE(obj));
    checkLevel(level);
    if (obj->paramAttrs->kind == PARAM_VALUE) {
      emitSW(codeBlock, src, frameOffset(PARAMETER_OFFSET(obj), 1), R_FP);
    } else {
      addr = pushReg();
      emitLW(codeBlock, addr, frameOffset(PARAMETER_OFFSET(obj), 1), R_FP);
      emitSW(codeBlock, src, 0, addr);
      popReg();
    }
    break;
  case OBJ_FUNCTION:
    level = computeNestedLevel(FUNCTION_SCOPE(obj));
    checkLevel(level);
    emitSW(codeBlock, src, returnValueOffset(obj), R_FP);
    break;
  default:
    break;
  }
  if (src != R_A0) popReg();
}

/* dia chi += chi so * kich thuoc phan tu (byte) */
void genArrayElementAddress(int elementSize) {
  int bytes = elementSize * WORD_BYTES;
  int shift = 0;
  Register index = topReg();

  while ((1 << shift) < bytes) shift++;
  if ((1 << shift) == bytes) {
    if (shift > 0)
      emitI(codeBlock, OP_SLLI, index, index, shift);
  } else {
    Register r = pushReg();
    genLi(r, bytes);
    emitR(codeBlock, OP_MUL, index, index, r);
    popReg();
  }
  genAD();
}

void genADI(int imm) {
  Register r = topReg();
  emitI(codeBlock, OP_ADDI, r, r, imm);
}

/* Cac doi so da nam tren ngan xep t (argStarts[i] la vi tri ma bat dau doi so i).
   Doi so i duoc dua vao a(i). Neu sau doi so i khong con loi goi nao (jal/ecall)
   thi sua lenh cuoi cua no ghi thang vao a(i), nguoc lai dung mv. */
void genPassArguments(CodeAddress* argStarts, int argCount) {
  int base, i, j, end, lastCallArg = -1;
  int retargeted[MAX_ARGUMENTS];
  Instruction* in;

  if (argCount > MAX_ARGUMENTS)
    codegenError("too many arguments (at most 8)");
  base = top - argCount;

  for (i = 0; i < argCount; i++) {
    end = (i + 1 < argCount) ? argStarts[i + 1] : codeBlock->codeCount;
    for (j = argStarts[i]; j < end; j++)
      if (codeBlock->code[j].op == OP_JAL || codeBlock->code[j].op == OP_ECALL)
        lastCallArg = i;
  }

  /* duyet nguoc de viec xoa lenh khong lam lech vi tri cac doi so phia truoc */
  for (i = argCount - 1; i >= 0; i--) {
    retargeted[i] = 0;
    if (i < lastCallArg) continue;
    end = (i + 1 < argCount) ? argStarts[i + 1] : codeBlock->codeCount;
    if (end <= argStarts[i]) continue;
    in = &codeBlock->code[end - 1];
    if (writesRd(in->op) && in->rd == tempRegs[base + i]) {
      in->rd = argRegs[i];
      retargeted[i] = 1;
      if (in->op == OP_MV && in->rs1 == in->rd)
        deleteInstruction(end - 1);
    }
  }

  for (i = 0; i < argCount; i++)
    if (!retargeted[i])
      emitMv(codeBlock, argRegs[i], tempRegs[base + i]);

  top = base;
}

CodeAddress newLabel(void) {
  return ++labelCount;
}

void genLabelL(CodeAddress label) {
  char name[MAX_SYM_LEN + 1];
  makeLabelName(label, name);
  genLabel(name);
}

/* ------------------------------------------------------------------ */

/* dia chi fp + offset */
void genLA(int level, int offset) {
  checkLevel(level);
  emitI(codeBlock, OP_ADDI, pushReg(), R_FP, offset);
}

/* gia tri tai offset(fp) */
void genLV(int level, int offset) {
  checkLevel(level);
  emitLW(codeBlock, pushReg(), offset, R_FP);
}

void genLC(WORD constant) {
  genLi(pushReg(), constant);
}

/* nap gian tiep: thay dia chi o dinh ngan xep bang gia tri tai dia chi do */
void genLI(void) {
  Register r = topReg();
  emitLW(codeBlock, r, 0, r);
}

/* cap phat / giai phong delta thanh ghi tren ngan xep thanh ghi t */
void genINT(int delta) {
  top += delta;
  if (top > NUM_TEMP_REGISTERS)
    codegenError("expression too complex (out of temporary registers t0-t6)");
}

void genDCT(int delta) {
  top -= delta;
  if (top < 0) top = 0;
}

Instruction* genJ(CodeAddress label) {
  char name[MAX_SYM_LEN + 1];
  makeLabelName(label, name);
  return emitJ(codeBlock, name);
}

/* nhay toi label khi dieu kien (genEQ, genNE, ...) sai */
Instruction* genFJ(CodeAddress label) {
  char name[MAX_SYM_LEN + 1];
  makeLabelName(label, name);
  return emitBranch(codeBlock, pendingBranch, condLeft, condRight, name);
}

void genHL(void) {
  genSyscall(10);
}

/* gia tri o dinh, dia chi ngay duoi */
void genST(void) {
  Register value = popReg();
  Register addr = popReg();
  emitSW(codeBlock, value, 0, addr);
}

void genCALL(int level, CodeAddress label) {
  char name[MAX_SYM_LEN + 1];
  makeLabelName(label, name);
  genCallLabel(name);
}

void genEP(void) {
  emitLW(codeBlock, R_RA, RETURN_ADDRESS_OFFSET, R_FP);
  emitMv(codeBlock, R_SP, R_FP);
  emitLW(codeBlock, R_FP, DYNAMIC_LINK_OFFSET, R_FP);
  emitRet(codeBlock);
}

void genEF(void) {
  emitLW(codeBlock, R_A0, returnValueOffset(symtab->currentScope->owner), R_FP);
  genEP();
}

void genRC(void) {
  genSyscall(12);
  emitMv(codeBlock, pushReg(), R_A0);
}

void genRI(void) {
  genSyscall(5);
  emitMv(codeBlock, pushReg(), R_A0);
}

void genWRC(void) {
  genSyscall(11);
}

void genWRI(void) {
  genSyscall(1);
}

void genWLN(void) {
  genLi(R_A0, 10);
  genSyscall(11);
}

void genAD(void) {
  genBinary(OP_ADD);
}

void genSB(void) {
  genBinary(OP_SUB);
}

void genML(void) {
  genBinary(OP_MUL);
}

void genDV(void) {
  genBinary(OP_DIV);
}

void genNEG(void) {
  Register r = topReg();
  emitNeg(codeBlock, r, r);
}

/* nhan doi dinh ngan xep */
void genCV(void) {
  Register r = topReg();
  emitMv(codeBlock, pushReg(), r);
}

/* Nhay khi dieu kien sai: = dung bne, != dung beq, < dung bge,
   <= dung bgt, > dung ble, >= dung blt */
void genEQ(void) {
  genCompare(OP_BNE);
}

void genNE(void) {
  genCompare(OP_BEQ);
}

void genGT(void) {
  genCompare(OP_BLE);
}

void genGE(void) {
  genCompare(OP_BLT);
}

void genLT(void) {
  genCompare(OP_BGE);
}

void genLE(void) {
  genCompare(OP_BGT);
}

void updateJ(Instruction* jmp, CodeAddress label) {
  makeLabelName(label, jmp->sym);
}

void updateFJ(Instruction* jmp, CodeAddress label) {
  makeLabelName(label, jmp->sym);
}

CodeAddress getCurrentCodeAddress(void) {
  return codeBlock->codeCount;
}

int isPredefinedFunction(Object* func) {
  return ((func == readiFunction) || (func == readcFunction));
}

int isPredefinedProcedure(Object* proc) {
  return ((proc == writeiProcedure) || (proc == writecProcedure) || (proc == writelnProcedure));
}

void initCodeBuffer(void) {
  mainCodeBlock = createCodeBlock(CODE_SIZE);
  subCodeBlock = createCodeBlock(CODE_SIZE);
  codeBlock = mainCodeBlock;
  globalCount = 0;
  labelCount = 0;
  top = 0;
}

static void writeDataSection(FILE* f) {
  int i;
  fprintf(f, ".data\n");
  for (i = 0; i < globalCount; i++) {
    if (globals[i].isArray)
      fprintf(f, "%s:  .space %d\n", globals[i].name, globals[i].size * WORD_BYTES);
    else
      fprintf(f, "%s:  .word 0\n", globals[i].name);
  }
  fprintf(f, ".text\n");
}

void printCodeBuffer(void) {
  writeDataSection(stdout);
  printCodeBlock(mainCodeBlock);
  if (subCodeBlock->codeCount > 0) {
    printf("\n");
    printCodeBlock(subCodeBlock);
  }
}

void cleanCodeBuffer(void) {
  freeCodeBlock(mainCodeBlock);
  freeCodeBlock(subCodeBlock);
}

int serialize(char* fileName) {
  FILE* f;

  f = fopen(fileName, "w");
  if (f == NULL) return IO_ERROR;
  writeDataSection(f);
  saveCode(mainCodeBlock, f);
  if (subCodeBlock->codeCount > 0) {
    fprintf(f, "\n");
    saveCode(subCodeBlock, f);
  }
  fclose(f);
  return IO_SUCCESS;
}
