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
#include "optimizer.h"

#define CODE_SIZE 10000
#define MAX_TEMP_REGS 7        /* t0..t6 */
#define MAX_ARG_REGS 8         /* a0..a7 */
#define MAX_CALL_DEPTH 100
#define MAX_GLOBALS 500
#define MAX_PROCS 500
#define LABEL_LEN 32
#define MAX_KNOWN_VARS 64      /* số biến được nhớ giá trị hằng trong một khối cơ bản */

extern SymTab* symtab;

extern Object* readiFunction;
extern Object* readcFunction;
extern Object* writeiProcedure;
extern Object* writecProcedure;
extern Object* writelnProcedure;

CodeBlock* codeBlock;          /* khối mã đang sinh */
CodeBlock* mainBlock;          /* thân chương trình chính (main) */
CodeBlock* subBlock;           /* các thủ tục, hàm */

/* t0..t(top-1) là stack thanh ghi tạm của biểu thức */
int top = 0;
/* a0..a(argTop-1) đang giữ đối số của lời gọi chưa thực hiện */
int argTop = 0; 
/* bộ đếm nhãn L1, L2, ... */
int labelCount = 0;

/* trạng thái thanh ghi được cất trước mỗi lời gọi thủ tục/hàm */
struct { int top; int argTop; } callStack[MAX_CALL_DEPTH];
int callDepth = 0;

/* biến toàn cục (khai báo trong .data) */
Object* globalObjs[MAX_GLOBALS];
char globalLabels[MAX_GLOBALS][LABEL_LEN];
int globalSizes[MAX_GLOBALS];
int globalCount = 0;

/* nhãn của các thủ tục, hàm; codeAddress của thủ tục/hàm là chỉ số trong bảng này */
char procLabels[MAX_PROCS][LABEL_LEN];
int procCount = 0;

/* Truyền hằng cục bộ: các biến đơn đang chắc chắn chứa hằng tại vị trí sinh mã hiện tại.
 * Bảng chỉ có giá trị trong một khối cơ bản, xem forgetConstants. */
struct { Object* obj; int constant; } knownVars[MAX_KNOWN_VARS];
int knownCount = 0;

/******************* tiện ích ******************************/

void codegenError(const char* msg) {
  fprintf(stderr, "kplc: %s\n", msg);
  exit(-1);
}

static void genRead(int service);

Register tempReg(int i) { return (Register) (R_T0 + i); }
Register argReg(int i) { return (Register) (R_A0 + i); }

Register pushReg(void) {
  if (top >= MAX_TEMP_REGS)
    codegenError("expression too complex: out of temporary registers t0-t6");
  return tempReg(top++);
}

Register popReg(void) { return tempReg(--top); }
Register topReg(void) { return tempReg(top - 1); }

Instruction* lastInstruction(void) {
  if (codeBlock->codeCount == 0) return NULL;
  return &codeBlock->code[codeBlock->codeCount - 1];
}

int isProducer(OpCode op) {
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

/* Nếu lệnh vừa sinh là "li r, c" thì bỏ lệnh đó, trả hằng về qua *c.
 * Chỉ gọi khi r là thanh ghi đỉnh, giá trị của r chưa được dùng ở đâu. */
static int takeConstant(Register r, int* c) {
  Instruction* last = lastInstruction();
  if (last == NULL || last->op != OP_LI || last->rd != r) return 0;
  *c = last->imm;
  codeBlock->codeCount--;
  return 1;
}

/******************* truyền hằng cục bộ ******************************/

/* Gọi ở ranh giới khối cơ bản (nhãn, lệnh nhảy, lời gọi) và khi ghi qua con trỏ
 * (tham biến, phần tử mảng), vì khi đó biến bất kỳ có thể bị đổi. */
static void forgetConstants(void) { knownCount = 0; }

/* Gọi ngay trước khi ghi giá trị ở đỉnh vào biến đơn obj: nhớ lại nếu đó là hằng
 * (lệnh vừa sinh là "li t(top-1), c"), ngược lại bỏ hằng cũ của obj. */
static void rememberStore(Object* obj) {
  Instruction* last = lastInstruction();
  int i;
  for (i = 0; i < knownCount; i++)
    if (knownVars[i].obj == obj) {
      knownVars[i] = knownVars[--knownCount];
      break;
    }
  if (last == NULL || last->op != OP_LI || last->rd != topReg()) return;
  if (knownCount == MAX_KNOWN_VARS) return;          /* bảng đầy: không ghi nhớ */
  knownVars[knownCount].obj = obj;
  knownVars[knownCount].constant = last->imm;
  knownCount ++;
}

/* Nếu obj đang chứa hằng thì đưa hằng đó lên đỉnh thay cho việc đọc bộ nhớ */
static int genKnownConstant(Object* obj) {
  int i;
  for (i = 0; i < knownCount; i++)
    if (knownVars[i].obj == obj) {
      emitLi(codeBlock, pushReg(), knownVars[i].constant);
      return 1;
    }
  return 0;
}

/* Lấy giá trị ở đỉnh để ghi vào bộ nhớ (chưa giảm top).
 * Nếu lệnh vừa sinh là "mv t(top-1), a0" (kết quả của hàm, READI, READC)
 * thì bỏ lệnh đó và ghi thẳng a0. */
static Register valueReg(void) {
  Register r = topReg();
  Instruction* last = lastInstruction();
  if (last != NULL && last->op == OP_MV && last->rd == r && last->rs1 == R_A0) {
    codeBlock->codeCount--;
    return R_A0;
  }
  return r;
}

/* Thanh ghi tạm để tính địa chỉ khi ghi giá trị value */
static Register scratchReg(Register value) {
  if (value == R_A0) return topReg();      /* t(top-1) đã rảnh */
  if (top >= MAX_TEMP_REGS)
    codegenError("expression too complex: out of temporary registers t0-t6");
  return tempReg(top);
}

/* Chuyển giá trị ở đỉnh vào thanh ghi target rồi bỏ khỏi đỉnh.
 * Nếu lệnh vừa sinh tạo ra giá trị đó thì ghi thẳng vào target. */
static void genMoveTop(Register target) {
  Register r = popReg();
  Instruction* last = lastInstruction();
  if (last != NULL && isProducer(last->op) && last->rd == r) {
    if (last->op == OP_MV && last->rs1 == target)
      codeBlock->codeCount--;               /* mv a0, a0 */
    else last->rd = target;
  } else emitMv(codeBlock, target, r);
}

static int isGlobalScope(Scope* scope) {
  return scope->owner->kind == OBJ_PROGRAM;
}

/* offset (byte, so với fp) của từ thứ index trong khung */
static int slotOffset(int index) {
  return -WORD_SIZE * (index + 1);
}

/* địa chỉ thấp nhất của biến; phần tử 0 của mảng nằm ở đó */
static int variableOffset(Object* var) {
  return -WORD_SIZE * (VARIABLE_OFFSET(var) + sizeOfType(var->varAttrs->type));
}

static int returnValueIndex(Scope* scope) {
  return RESERVED_WORDS + hasStaticLink(scope);
}

static int frameBytes(Scope* scope) {
  int bytes = scope->frameSize * WORD_SIZE;
  return (bytes + 15) / 16 * 16;
}

static Scope* ownerScope(Object* owner) {
  if (owner->kind == OBJ_FUNCTION) return owner->funcAttrs->scope;
  return owner->procAttrs->scope;
}

static ObjectNode* ownerParams(Object* owner) {
  if (owner->kind == OBJ_FUNCTION) return owner->funcAttrs->paramList;
  return owner->procAttrs->paramList;
}

static CodeAddress ownerAddress(Object* owner) {
  if (owner->kind == OBJ_FUNCTION) return owner->funcAttrs->codeAddress;
  return owner->procAttrs->codeAddress;
}

/* Nhãn dạng L<số> dành cho lệnh nhảy */
int isBranchLabel(const char* name) {
  int i;
  if (name[0] != 'L' || name[1] == '\0') return 0;
  for (i = 1; name[i] != '\0'; i++)
    if (name[i] < '0' || name[i] > '9') return 0;
  return 1;
}

static int isLabelTaken(const char* name) {
  int i;
  if (isBranchLabel(name) || strcmp(name, "main") == 0) return 1;
  for (i = 0; i < globalCount; i++)
    if (strcmp(globalLabels[i], name) == 0) return 1;
  for (i = 0; i < procCount; i++)
    if (strcmp(procLabels[i], name) == 0) return 1;
  return 0;
}

static int isProcLabel(const char* name) {
  int i;
  for (i = 0; i < procCount; i++)
    if (strcmp(procLabels[i], name) == 0) return 1;
  return 0;
}

static const char* globalLabel(Object* var) {
  int i;
  for (i = 0; i < globalCount; i++)
    if (globalObjs[i] == var) return globalLabels[i];
  codegenError("unknown global variable");
  return NULL;
}

/* Đưa vào reg địa chỉ khung của phạm vi cách phạm vi hiện tại level mức
 * (đi theo liên kết tĩnh). Trả về thanh ghi chứa địa chỉ khung đó. */
static Register genFrameBase(int level, Register reg) {
  if (level == 0) return R_FP;
  emitLw(codeBlock, reg, slotOffset(STATIC_LINK_INDEX), R_FP);
  while (--level > 0)
    emitLw(codeBlock, reg, slotOffset(STATIC_LINK_INDEX), reg);
  return reg;
}

/* Các ô trong khung: địa chỉ, giá trị, ghi */
static void genSlotAddress(int level, int offset) {
  Register r = pushReg();
  Register base = genFrameBase(level, r);
  emitI(codeBlock, OP_ADDI, r, base, offset);
}

static void genSlotValue(int level, int offset) {
  Register r = pushReg();
  Register base = genFrameBase(level, r);
  emitLw(codeBlock, r, offset, base);
}

static void genSlotStore(int level, int offset) {
  Register v = valueReg();
  Register base = R_FP;
  if (level > 0) base = genFrameBase(level, scratchReg(v));
  emitSw(codeBlock, v, offset, base);
  top--;
}

/******************* bảng ký hiệu và khung ******************************/

int computeNestedLevel(Scope* scope) {
  int level = 0;
  Scope* tmp = symtab->currentScope;
  while (tmp != scope) {
    tmp = tmp->outer;
    level ++;
  }
  return level;
}

/* Chỉ thủ tục/hàm lồng trong thủ tục/hàm khác mới cần liên kết tĩnh */
int hasStaticLink(Scope* scope) {
  return (scope->outer != NULL) && (scope->outer->owner->kind != OBJ_PROGRAM);
}

/* Gọi ngay sau khi khai báo thủ tục/hàm, trước khi khai báo tham số:
 * dành chỗ cho liên kết tĩnh và giá trị trả về */
void reserveFrameSlots(Object* owner) {
  Scope* scope = ownerScope(owner);
  if (hasStaticLink(scope)) scope->frameSize ++;
  if (owner->kind == OBJ_FUNCTION) scope->frameSize ++;
}

/* Ghi nhận biến của chương trình chính vào .data */
void declareGlobalVariables(void) {
  ObjectNode* node;
  Object* var;
  Scope* scope = symtab->currentScope;

  if (!isGlobalScope(scope)) return;
  for (node = scope->objList; node != NULL; node = node->next) {
    var = node->object;
    if (var->kind != OBJ_VARIABLE) continue;
    if (globalCount >= MAX_GLOBALS) codegenError("too many global variables");
    globalObjs[globalCount] = var;
    if (isBranchLabel(var->name))
      sprintf(globalLabels[globalCount], "%s_", var->name);
    else strcpy(globalLabels[globalCount], var->name);
    globalSizes[globalCount] = sizeOfType(var->varAttrs->type) * WORD_SIZE;
    globalCount ++;
  }
}

/* Tạo nhãn không trùng cho thủ tục/hàm, trả về chỉ số của nhãn */
CodeAddress newProcedureLabel(char* name) {
  int n = 1;
  if (procCount >= MAX_PROCS) codegenError("too many procedures");
  strcpy(procLabels[procCount], name);
  while (isLabelTaken(procLabels[procCount]))
    sprintf(procLabels[procCount], "%s_%d", name, n++);
  return procCount++;
}

/******************* biến, tham số, giá trị trả về ******************************/

void genVariableAddress(Object* var) {
  if (isGlobalScope(VARIABLE_SCOPE(var)))
    emitLa(codeBlock, pushReg(), globalLabel(var));
  else genSlotAddress(computeNestedLevel(VARIABLE_SCOPE(var)), variableOffset(var));
}

void genVariableValue(Object* var) {
  Register r;
  if (genKnownConstant(var)) return;
  if (isGlobalScope(VARIABLE_SCOPE(var))) {
    r = pushReg();
    emitLa(codeBlock, r, globalLabel(var));
    emitLw(codeBlock, r, 0, r);
  } else genSlotValue(computeNestedLevel(VARIABLE_SCOPE(var)), variableOffset(var));
}

void genVariableStore(Object* var) {
  Register v, a;
  rememberStore(var);
  if (isGlobalScope(VARIABLE_SCOPE(var))) {
    v = valueReg();
    a = scratchReg(v);
    emitLa(codeBlock, a, globalLabel(var));
    emitSw(codeBlock, v, 0, a);
    top--;
  } else genSlotStore(computeNestedLevel(VARIABLE_SCOPE(var)), variableOffset(var));
}

/* tham trị: địa chỉ ô trong khung; tham biến: địa chỉ cất trong ô */
void genParameterAddress(Object* param) {
  int level = computeNestedLevel(PARAMETER_SCOPE(param));
  int offset = slotOffset(PARAMETER_OFFSET(param));
  if (param->paramAttrs->kind == PARAM_REFERENCE)
    genSlotValue(level, offset);
  else genSlotAddress(level, offset);
}

/* nội dung ô trong khung (với tham biến là địa chỉ, cần genLoadVariable để lấy giá trị) */
void genParameterValue(Object* param) {
  if (genKnownConstant(param)) return;       /* chỉ tham trị mới được ghi nhớ */
  genSlotValue(computeNestedLevel(PARAMETER_SCOPE(param)), slotOffset(PARAMETER_OFFSET(param)));
}

void genParameterStore(Object* param) {
  int level = computeNestedLevel(PARAMETER_SCOPE(param));
  int offset = slotOffset(PARAMETER_OFFSET(param));
  Register v, a, base;

  if (param->paramAttrs->kind == PARAM_VALUE) {
    rememberStore(param);
    genSlotStore(level, offset);
  } else {
    forgetConstants();
    v = valueReg();
    a = scratchReg(v);
    base = genFrameBase(level, a);
    emitLw(codeBlock, a, offset, base);     /* a = địa chỉ của biến thực sự */
    emitSw(codeBlock, v, 0, a);
    top--;
  }
}

void genReturnValueAddress(Object* func) {
  Scope* scope = func->funcAttrs->scope;
  genSlotAddress(computeNestedLevel(scope), slotOffset(returnValueIndex(scope)));
}

void genReturnValueValue(Object* func) {
  Scope* scope = func->funcAttrs->scope;
  if (genKnownConstant(func)) return;
  genSlotValue(computeNestedLevel(scope), slotOffset(returnValueIndex(scope)));
}

void genReturnValueStore(Object* func) {
  Scope* scope = func->funcAttrs->scope;
  rememberStore(func);
  genSlotStore(computeNestedLevel(scope), slotOffset(returnValueIndex(scope)));
}

/******************* vế trái của phép gán ******************************/
/* Với phần tử mảng, compileLValue đã đưa địa chỉ phần tử vào đỉnh;
 * với biến đơn, tham số, tên hàm thì chưa sinh gì. */

static int isArrayLValue(Object* lvalue) {
  return (lvalue->kind == OBJ_VARIABLE) && (lvalue->varAttrs->type->typeClass == TP_ARRAY);
}

void genLValueAddress(Object* lvalue) {
  switch (lvalue->kind) {
  case OBJ_VARIABLE:
    if (!isArrayLValue(lvalue)) genVariableAddress(lvalue);
    break;
  case OBJ_PARAMETER:
    genParameterAddress(lvalue);
    break;
  case OBJ_FUNCTION:
    genReturnValueAddress(lvalue);
    break;
  default:
    break;
  }
}

void genLValueValue(Object* lvalue) {
  Register r;
  switch (lvalue->kind) {
  case OBJ_VARIABLE:
    if (isArrayLValue(lvalue)) {
      r = pushReg();
      emitLw(codeBlock, r, 0, tempReg(top - 2));
    } else genVariableValue(lvalue);
    break;
  case OBJ_PARAMETER:
    genParameterValue(lvalue);
    if (lvalue->paramAttrs->kind == PARAM_REFERENCE) {
      Register r = topReg();
      emitLw(codeBlock, r, 0, r);
    }
    break;
  case OBJ_FUNCTION:
    genReturnValueValue(lvalue);
    break;
  default:
    break;
  }
}

/* Ghi giá trị ở đỉnh vào vế trái; địa chỉ phần tử mảng (nếu có) vẫn giữ lại */
void genLValueStore(Object* lvalue) {
  Register v;
  switch (lvalue->kind) {
  case OBJ_VARIABLE:
    if (isArrayLValue(lvalue)) {
      forgetConstants();
      v = valueReg();
      emitSw(codeBlock, v, 0, tempReg(top - 2));
      top--;
    } else genVariableStore(lvalue);
    break;
  case OBJ_PARAMETER:
    genParameterStore(lvalue);
    break;
  case OBJ_FUNCTION:
    genReturnValueStore(lvalue);
    break;
  default:
    break;
  }
}

/* Giải phóng thanh ghi giữ địa chỉ phần tử mảng */
void genLValueFree(Object* lvalue) {
  if (isArrayLValue(lvalue)) top--;
}

/******************* khung chương trình, thủ tục, hàm ******************************/

/* Đầu thân chương trình chính / thủ tục / hàm */
void genBlockEntry(void) {
  Scope* scope = symtab->currentScope;
  Object* owner = scope->owner;
  ObjectNode* node;
  int frame, i;

  if (owner->kind == OBJ_PROGRAM) {
    codeBlock = mainBlock;
    genLabel("main");
    emitMv(codeBlock, R_FP, R_SP);
    return;
  }

  frame = frameBytes(scope);
  genLabel(procLabels[ownerAddress(owner)]);
  /* prologue */
  emitI(codeBlock, OP_ADDI, R_SP, R_SP, -frame);
  emitSw(codeBlock, R_RA, frame - WORD_SIZE, R_SP);
  emitSw(codeBlock, R_FP, frame - 2 * WORD_SIZE, R_SP);
  emitI(codeBlock, OP_ADDI, R_FP, R_SP, frame);
  if (hasStaticLink(scope))
    emitSw(codeBlock, R_T6, slotOffset(STATIC_LINK_INDEX), R_FP);
  /* cất tham số vào khung */
  for (node = ownerParams(owner), i = 0; node != NULL; node = node->next, i++) {
    if (i >= MAX_ARG_REGS) codegenError("too many parameters (at most 8)");
    emitSw(codeBlock, argReg(i), slotOffset(PARAMETER_OFFSET(node->object)), R_FP);
  }
}

/* epilogue của thủ tục */
void genEpilogueProcedure(void) {
  emitLw(codeBlock, R_RA, -WORD_SIZE, R_FP);
  emitMv(codeBlock, R_SP, R_FP);
  emitLw(codeBlock, R_FP, -2 * WORD_SIZE, R_FP);
  emitRet(codeBlock);
}

/* epilogue của hàm: giá trị trả về đặt vào a0 */
void genEpilogueFunction(void) {
  emitLw(codeBlock, R_A0, slotOffset(returnValueIndex(symtab->currentScope)), R_FP);
  genEpilogueProcedure();
}

/******************* lời gọi thủ tục, hàm ******************************/

/* Trước khi tính đối số: cất các thanh ghi t, a đang dùng vào ngăn xếp */
void genCallBegin(void) {
  int n = top + argTop;
  int i;

  if (callDepth >= MAX_CALL_DEPTH) codegenError("calls nested too deeply");
  callStack[callDepth].top = top;
  callStack[callDepth].argTop = argTop;
  callDepth ++;

  if (n > 0) {
    emitI(codeBlock, OP_ADDI, R_SP, R_SP, -n * WORD_SIZE);
    for (i = 0; i < top; i++)
      emitSw(codeBlock, tempReg(i), i * WORD_SIZE, R_SP);
    for (i = 0; i < argTop; i++)
      emitSw(codeBlock, argReg(i), (top + i) * WORD_SIZE, R_SP);
  }
  top = 0;
  argTop = 0;
}

/* Sau jal: lấy kết quả (nếu có) rồi nạp lại các thanh ghi đã cất */
void genCallEnd(int hasResult) {
  int savedTop, savedArgTop, n, i;

  forgetConstants();
  callDepth --;
  savedTop = callStack[callDepth].top;
  savedArgTop = callStack[callDepth].argTop;
  n = savedTop + savedArgTop;

  if (hasResult) {
    if (savedTop >= MAX_TEMP_REGS)
      codegenError("expression too complex: out of temporary registers t0-t6");
    emitMv(codeBlock, tempReg(savedTop), R_A0);
  }
  if (n > 0) {
    for (i = 0; i < savedTop; i++)
      emitLw(codeBlock, tempReg(i), i * WORD_SIZE, R_SP);
    for (i = 0; i < savedArgTop; i++)
      emitLw(codeBlock, argReg(i), (savedTop + i) * WORD_SIZE, R_SP);
    emitI(codeBlock, OP_ADDI, R_SP, R_SP, n * WORD_SIZE);
  }
  top = savedTop + hasResult;
  argTop = savedArgTop;
}

/* Đối số vừa tính (ở đỉnh) chuyển vào thanh ghi a kế tiếp */
void genArgument(void) {
  if (argTop >= MAX_ARG_REGS) codegenError("too many arguments (at most 8)");
  genMoveTop(argReg(argTop));
  argTop ++;
}

/* Liên kết tĩnh của thủ tục được gọi truyền qua t6 */
void genStaticLink(int level) {
  if (level == 0) {
    emitMv(codeBlock, R_T6, R_FP);
    return;
  }
  emitLw(codeBlock, R_T6, slotOffset(STATIC_LINK_INDEX), R_FP);
  while (--level > 0)
    emitLw(codeBlock, R_T6, slotOffset(STATIC_LINK_INDEX), R_T6);
}

void genPredefinedProcedureCall(Object* proc) {
  if (proc == writeiProcedure) {
    genMoveTop(R_A0);
    genSyscall(1);
  }
  else if (proc == writecProcedure) {
    genMoveTop(R_A0);
    genSyscall(11);
  }
  else if (proc == writelnProcedure) {
    genLi(R_A0, 10);
    genSyscall(11);
  }
}

void genProcedureCall(Object* proc) {
  Scope* scope = proc->procAttrs->scope;
  if (hasStaticLink(scope))
    genStaticLink(computeNestedLevel(scope->outer));
  emitJal(codeBlock, procLabels[proc->procAttrs->codeAddress]);
  genCallEnd(0);
}

void genPredefinedFunctionCall(Object* func) {
  if (func == readiFunction)
    genRead(5);
  else if (func == readcFunction)
    genRead(12);
}

void genFunctionCall(Object* func) {
  Scope* scope = func->funcAttrs->scope;
  if (hasStaticLink(scope))
    genStaticLink(computeNestedLevel(scope->outer));
  emitJal(codeBlock, procLabels[func->funcAttrs->codeAddress]);
  genCallEnd(1);
}

/******************* lệnh cơ bản ******************************/

void genLi(Register rd, int v) {
  emitLi(codeBlock, rd, v);
}

void genEcall(void) {
  emitEcall(codeBlock);
}

void genLabel(const char* l) {
  forgetConstants();
  emitLabel(codeBlock, l);
}

void genSyscall(int v) {
  genLi(R_A7, v);
  genEcall();
}

/* Sinh nhãn mới L<n> tại vị trí hiện tại */
CodeAddress genNewLabel(void) {
  char label[LABEL_LEN];
  labelCount ++;
  sprintf(label, "L%d", labelCount);
  genLabel(label);
  return labelCount;
}

Instruction* genJ(CodeAddress label) {
  char name[LABEL_LEN] = "";
  if (label != DC_VALUE) sprintf(name, "L%d", label);
  forgetConstants();
  return emitJ(codeBlock, name);
}

/* jmp là NULL khi điều kiện luôn đúng nên không có lệnh rẽ nhánh, xem genBranch */
void updateJ(Instruction* jmp, CodeAddress label) {
  if (jmp == NULL) return;
  sprintf(jmp->sym, "L%d", label);
}

/******************* biểu thức ******************************/

void genLoadConstant(WORD constant) {
  genLi(pushReg(), constant);
}

/* đỉnh = mem[đỉnh] */
void genLoadIndirect(void) {
  Register r = topReg();
  emitLw(codeBlock, r, 0, r);
}

/* Phép tính 32 bit, tràn thì quay vòng như lệnh máy */
static int wrapAdd(int a, int b) { return (int) ((unsigned) a + (unsigned) b); }
static int wrapSub(int a, int b) { return (int) ((unsigned) a - (unsigned) b); }
static int wrapMul(int a, int b) { return (int) ((unsigned) a * (unsigned) b); }

/* k nếu c = 2^k, ngược lại -1 */
static int log2Exact(int c) {
  int k;
  for (k = 0; k < 31; k++)
    if (c == (1 << k)) return k;
  return -1;
}

/* nhân chỉ số ở đỉnh với kích thước phần tử (tính theo từ) */
void genScale(int elementSize) {
  int bytes = elementSize * WORD_SIZE;
  int shift = 0;
  Register r = topReg();
  Register s;
  int c;

  if (takeConstant(r, &c)) {
    genLi(r, wrapMul(c, bytes));
    return;
  }
  while ((1 << shift) < bytes) shift++;
  if ((1 << shift) == bytes) {
    emitI(codeBlock, OP_SLLI, r, r, shift);
  } else {
    s = pushReg();
    genLi(s, bytes);
    top--;
    emitR(codeBlock, OP_MUL, r, r, s);
  }
}

/* Các phép toán hai ngôi: cả hai toán hạng đều là hằng (hai lệnh cuối là li) thì
 * tính luôn lúc dịch; toán hạng phải là phần tử trung hoà (x + 0, x - 0, x * 1, x / 1)
 * hoặc x * 0 thì không cần lệnh tính; x * 2^k thì dịch trái k bit thay cho mul. */
void genAdd(void) {
  Register b = popReg();
  Register a = topReg();
  int x, y;
  if (takeConstant(b, &y)) {
    if (takeConstant(a, &x)) { genLi(a, wrapAdd(x, y)); return; }
    if (y == 0) return;
    genLi(b, y);
  }
  emitR(codeBlock, OP_ADD, a, a, b);
}

void genSub(void) {
  Register b = popReg();
  Register a = topReg();
  int x, y;
  if (takeConstant(b, &y)) {
    if (takeConstant(a, &x)) { genLi(a, wrapSub(x, y)); return; }
    if (y == 0) return;
    genLi(b, y);
  }
  emitR(codeBlock, OP_SUB, a, a, b);
}

void genMul(void) {
  Register b = popReg();
  Register a = topReg();
  int x, y, k;
  if (takeConstant(b, &y)) {
    if (takeConstant(a, &x)) { genLi(a, wrapMul(x, y)); return; }
    if (y == 0) { genLi(a, 0); return; }
    if (y == 1) return;
    k = log2Exact(y);
    if (k > 0) { emitI(codeBlock, OP_SLLI, a, a, k); return; }
    genLi(b, y);
  }
  emitR(codeBlock, OP_MUL, a, a, b);
}

void genDiv(void) {
  Register b = popReg();
  Register a = topReg();
  int x, y;
  if (takeConstant(b, &y)) {
    if (y == 1) return;
    /* chia cho 0: để lúc chạy quyết định */
    if (y != 0 && takeConstant(a, &x)) {
      genLi(a, (y == -1) ? wrapSub(0, x) : x / y);
      return;
    }
    genLi(b, y);
  }
  emitR(codeBlock, OP_DIV, a, a, b);
}

void genNeg(void) {
  Register r = topReg();
  int x;
  if (takeConstant(r, &x)) genLi(r, wrapSub(0, x));
  else emitNeg(codeBlock, r, r);
}

static int isBranchTaken(OpCode op, int x, int y) {
  switch (op) {
  case OP_BEQ: return x == y;
  case OP_BNE: return x != y;
  case OP_BLT: return x < y;
  case OP_BGE: return x >= y;
  case OP_BGT: return x > y;
  default:     return x <= y;                /* OP_BLE */
  }
}

/* So sánh hai giá trị ở đỉnh rồi rẽ nhánh; lệnh rẽ nhánh kết thúc khối cơ bản.
 * Cả hai đều là hằng thì biết trước hướng đi: luôn nhảy thì sinh j, không bao giờ nhảy
 * thì không sinh gì và trả về NULL. */
static Instruction* genBranch(OpCode op) {
  Register b = popReg();
  Register a = popReg();
  int x, y;
  if (takeConstant(b, &y)) {
    if (takeConstant(a, &x)) {
      if (!isBranchTaken(op, x, y)) return NULL;
      return genJ(DC_VALUE);
    }
    genLi(b, y);
  }
  forgetConstants();
  return emitBranch(codeBlock, op, a, b, "");
}

Instruction* genBeq(void) { return genBranch(OP_BEQ); }
Instruction* genBne(void) { return genBranch(OP_BNE); }
Instruction* genBlt(void) { return genBranch(OP_BLT); }
Instruction* genBge(void) { return genBranch(OP_BGE); }
Instruction* genBgt(void) { return genBranch(OP_BGT); }
Instruction* genBle(void) { return genBranch(OP_BLE); }

/* đỉnh = đỉnh + imm (addi, không cần nạp hằng vào thanh ghi khác) */
void genAddi(int imm) {
  Register r = topReg();
  emitI(codeBlock, OP_ADDI, r, r, imm);
}

/******************* vào/ra ******************************/

/* READI/READC: kết quả ở a0, chuyển vào thanh ghi tạm.
 * a0 (và a7) đang giữ đối số thì cất lại quanh ecall. */
static void genRead(int service) {
  int saveA0 = (argTop > 0);
  int saveA7 = (argTop >= MAX_ARG_REGS);
  int n = saveA0 + saveA7;

  if (n > 0) {
    emitI(codeBlock, OP_ADDI, R_SP, R_SP, -n * WORD_SIZE);
    emitSw(codeBlock, R_A0, 0, R_SP);
    if (saveA7) emitSw(codeBlock, R_A7, WORD_SIZE, R_SP);
  }
  genSyscall(service);
  emitMv(codeBlock, pushReg(), R_A0);
  if (n > 0) {
    emitLw(codeBlock, R_A0, 0, R_SP);
    if (saveA7) emitLw(codeBlock, R_A7, WORD_SIZE, R_SP);
    emitI(codeBlock, OP_ADDI, R_SP, R_SP, n * WORD_SIZE);
  }
}

/******************* khác ******************************/

int isPredefinedFunction(Object* func) {
  return ((func == readiFunction) || (func == readcFunction));
}

int isPredefinedProcedure(Object* proc) {
  return ((proc == writeiProcedure) || (proc == writecProcedure) || (proc == writelnProcedure));
}

void initCodeBuffer(void) {
  mainBlock = createCodeBlock(CODE_SIZE);
  subBlock = createCodeBlock(CODE_SIZE);
  codeBlock = subBlock;
}

/* Gọi một lần sau khi dịch xong (mọi nhãn nhảy đã được điền) */
void optimizeCodeBuffer(void) {
  removeUnreachableCode(mainBlock);
  removeUnreachableCode(subBlock);
  optimizeJumps(mainBlock);
  optimizeJumps(subBlock);
  removeDeadCode(mainBlock);
  removeDeadCode(subBlock);
}

static void writeBlock(CodeBlock* block, FILE* f) {
  int i;
  char buffer[MAX_INSTRUCTION_LEN];
  for (i = 0; i < block->codeCount; i++) {
    if (block->code[i].op == OP_LABEL && isProcLabel(block->code[i].sym))
      fprintf(f, "\n");
    formatInstruction(&block->code[i], buffer);
    fprintf(f, "%s\n", buffer);
  }
}

/* .data (biến toàn cục), rồi .text: main trước, các thủ tục sau */
static void writeProgram(FILE* f) {
  int i;
  fprintf(f, ".data\n");
  for (i = 0; i < globalCount; i++) {
    if (globalSizes[i] == WORD_SIZE)
      fprintf(f, "%s:  .word 0\n", globalLabels[i]);
    else fprintf(f, "%s:  .space %d\n", globalLabels[i], globalSizes[i]);
  }
  fprintf(f, ".text\n");
  writeBlock(mainBlock, f);
  writeBlock(subBlock, f);
}

void printCodeBuffer(void) {
  writeProgram(stdout);
}

void cleanCodeBuffer(void) {
  freeCodeBlock(mainBlock);
  freeCodeBlock(subBlock);
}

int serialize(char* fileName) {
  FILE* f;

  f = fopen(fileName, "w");
  if (f == NULL) return IO_ERROR;
  writeProgram(f);
  fclose(f);
  return IO_SUCCESS;
}
