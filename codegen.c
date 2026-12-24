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
#define MAX_SAVED_REGS 11      /* s1..s11 */
#define MAIN_PROC MAX_PROCS    /* chỉ số của chương trình chính trong procInfos */
#define LABEL_LEN 32
#define IMM_MIN (-2048)         /* hằng tức thời 12 bit của addi, lw, sw */
#define IMM_MAX 2047

extern SymTab* symtab;

extern Object* readiFunction;
extern Object* readcFunction;
extern Object* writeiProcedure;
extern Object* writecProcedure;
extern Object* writelnProcedure;

CodeBlock* codeBlock;          /* khối mã đang sinh */
CodeBlock* mainBlock;          /* thân chương trình chính (main) */
CodeBlock* subBlock;           /* các thủ tục, hàm */

/* Ngăn xếp toán hạng của biểu thức: operands[i].reg là nơi chứa giá trị thứ i,
 * hoặc t<i> (giá trị tạm), hoặc thanh ghi của một biến (chỉ được đọc). */
typedef struct { Register reg; } Operand;
Operand operands[MAX_TEMP_REGS];
int top = 0;
/* a0..a(argTop-1) đang giữ đối số của lời gọi chưa thực hiện */
int argTop = 0; 
/* bộ đếm nhãn L1, L2, ... */
int labelCount = 0;

/* trạng thái thanh ghi được cất trước mỗi lời gọi thủ tục/hàm */
struct { int top; int argTop; Operand operands[MAX_TEMP_REGS]; } callStack[MAX_CALL_DEPTH];
int callDepth = 0;

/* biến toàn cục (khai báo trong .data) */
Object* globalObjs[MAX_GLOBALS];
char globalLabels[MAX_GLOBALS][LABEL_LEN];
int globalSizes[MAX_GLOBALS];
int globalOffsets[MAX_GLOBALS];  /* so với gp */
int globalCount = 0;

/* nhãn của các thủ tục, hàm; codeAddress của thủ tục/hàm là chỉ số trong bảng này */
char procLabels[MAX_PROCS][LABEL_LEN];
int procCount = 0;

/* Thông tin về biến, tham số, giá trị trả về; chỉ số là declIndex */
typedef struct {
  int isScalar;                /* biến đơn, tham số hoặc giá trị trả về của hàm */
  int uses;                    /* số lần đọc, ghi trong mã nguồn */
  int inMemory;                /* bị lấy địa chỉ, hoặc bị thủ tục con dùng */
  int writtenInProc;           /* biến toàn cục bị một thủ tục/hàm gán */
  int proc;                    /* thủ tục chứa biến, hoặc MAIN_PROC */
  int paramIndex;              /* thứ tự tham số, -1 nếu không phải tham số */
  int isReturnValue;
  int offset;                  /* ô dành cho biến trong khung */
  Register reg;                /* thanh ghi được cấp, R_NONE: ở bộ nhớ */
} VarInfo;

typedef struct {
  int paramCount;
  int maxTemps;                /* số thanh ghi t mà biểu thức cần */
  int hasCall;                 /* có gọi thủ tục/hàm khác: không phải thủ tục lá */
  int hasEcall;                /* có vào/ra: a0, a7 bị ghi đè */
  int usesLink;                /* cần liên kết tĩnh trong khung */
} ProcInfo;

VarInfo* varInfos = NULL;
int varInfoCount = 0;
ProcInfo procInfos[MAX_PROCS + 1];
int collecting = 1;            /* 1: lượt thu thập, 0: lượt sinh mã thật */
int globalRegCount = 0;        /* s1..s<globalRegCount> giữ biến toàn cục */

/******************* tiện ích ******************************/

void codegenError(const char* msg) {
  fprintf(stderr, "kplc: %s\n", msg);
  exit(-1);
}

static void genRead(int service);

Register tempReg(int i) { return (Register) (R_T0 + i); }
Register argReg(int i) { return (Register) (R_A0 + i); }

static CodeAddress ownerAddress(Object* owner) {
  if (owner->kind == OBJ_FUNCTION) return owner->funcAttrs->codeAddress;
  return owner->procAttrs->codeAddress;
}

static ProcInfo* scopeInfo(Scope* scope) {
  if (scope->owner->kind == OBJ_PROGRAM) return &procInfos[MAIN_PROC];
  return &procInfos[ownerAddress(scope->owner)];
}

static ProcInfo* currentProc(void) { return scopeInfo(symtab->currentScope); }

static VarInfo* varInfo(Object* obj) {
  int i, n;
  if (obj->declIndex >= varInfoCount) {
    n = 2 * obj->declIndex + 64;
    varInfos = (VarInfo*) realloc(varInfos, n * sizeof(VarInfo));
    if (varInfos == NULL) codegenError("out of memory");
    memset(varInfos + varInfoCount, 0, (n - varInfoCount) * sizeof(VarInfo));
    for (i = varInfoCount; i < n; i++) {
      varInfos[i].reg = R_NONE;
      varInfos[i].proc = -1;     /* không phải biến */
    }
    varInfoCount = n;
  }
  return &varInfos[obj->declIndex];
}

/* Thanh ghi tạm t<i>, ghi nhận để biết thủ tục còn thừa những thanh ghi t nào */
static Register useTemp(int i) {
  ProcInfo* proc = currentProc();
  if (i >= MAX_TEMP_REGS)
    codegenError("expression too complex: out of temporary registers t0-t6");
  if (i >= proc->maxTemps) {
    /* t<maxTemps>.. có thể đã cấp cho biến */
    if (!collecting) codegenError("internal error: temporary register not reserved");
    proc->maxTemps = i + 1;
  }
  return tempReg(i);
}

static void pushOperand(Register reg) {
  useTemp(top);                /* giữ chỗ t<top> phòng khi phải chép giá trị ra */
  operands[top++].reg = reg;
}

Register pushReg(void) {
  pushOperand(tempReg(top));
  return tempReg(top - 1);
}

Register popReg(void) { return operands[--top].reg; }
Register topReg(void) { return operands[top - 1].reg; }

/* Toán hạng i nằm trong thanh ghi tạm của nó, không phải trong thanh ghi của biến */
static int isTemp(int i) { return operands[i].reg == tempReg(i); }

/* Kết quả của phép tính luôn ghi vào thanh ghi tạm của đỉnh, không ghi đè lên biến */
static Register resultReg(void) {
  operands[top - 1].reg = tempReg(top - 1);
  return tempReg(top - 1);
}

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

static int fitsImm(int v) { return v >= IMM_MIN && v <= IMM_MAX; }

/* Nếu toán hạng i là hằng, tức lệnh vừa sinh là "li t<i>, c", thì bỏ lệnh đó, trả
 * hằng về qua *c. Chỉ gọi khi giá trị đó chưa được dùng ở đâu. */
static int takeConstant(int i, int* c) {
  Instruction* last = lastInstruction();
  if (!isTemp(i) || last == NULL || last->op != OP_LI || last->rd != tempReg(i)) return 0;
  *c = last->imm;
  codeBlock->codeCount--;
  return 1;
}

/* Lấy giá trị ở đỉnh để ghi vào bộ nhớ (chưa giảm top).
 * Nếu lệnh vừa sinh là "mv t(top-1), a0" (kết quả của hàm, READI, READC)
 * thì bỏ lệnh đó và ghi thẳng a0; nếu là "li t(top-1), 0" thì ghi thẳng zero. */
static Register valueReg(void) {
  Register r = topReg();
  Instruction* last = lastInstruction();
  if (!isTemp(top - 1) || last == NULL) return r;
  if (last->op == OP_MV && last->rd == r && last->rs1 == R_A0) {
    codeBlock->codeCount--;
    return R_A0;
  }
  if (last->op == OP_LI && last->rd == r && last->imm == 0) {
    codeBlock->codeCount--;
    return R_ZERO;
  }
  return r;
}

/* Thanh ghi tạm để tính địa chỉ khi ghi giá trị value */
static Register scratchReg(Register value) {
  if (value != tempReg(top - 1)) return tempReg(top - 1);      /* t(top-1) đang rảnh */
  return useTemp(top);
}

/* Chuyển giá trị ở đỉnh vào thanh ghi target rồi bỏ khỏi đỉnh.
 * Nếu lệnh vừa sinh tạo ra giá trị tạm đó thì ghi thẳng vào target. */
static void genMoveTop(Register target) {
  int isTemporary = isTemp(top - 1);
  Register r = popReg();
  Instruction* last = lastInstruction();
  if (r == target) return;
  if (isTemporary && last != NULL && isProducer(last->op) && last->rd == r) {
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

/* Nhãn dạng L<số> dành cho lệnh nhảy */
static int isBranchLabel(const char* name) {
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

static int globalIndex(Object* var) {
  int i;
  for (i = 0; i < globalCount; i++)
    if (globalObjs[i] == var) return i;
  codegenError("unknown global variable");
  return -1;
}

/* Tìm cách truy cập biến toàn cục: trả về thanh ghi nền, offset đặt vào *offset.
 * Bình thường là gp; biến nằm quá xa gp thì nạp địa chỉ vào reg bằng la. */
static Register genGlobalBase(Object* var, Register reg, int* offset) {
  int i = globalIndex(var);
  if (fitsImm(globalOffsets[i])) {
    *offset = globalOffsets[i];
    return R_GP;
  }
  emitLa(codeBlock, reg, globalLabels[i]);
  *offset = 0;
  return reg;
}

/* Ghi nhận: đi ra level mức cần liên kết tĩnh của level phạm vi tính từ hiện tại */
static void useStaticLinks(int level) {
  Scope* scope = symtab->currentScope;
  for (; level > 0; level--, scope = scope->outer)
    scopeInfo(scope)->usesLink = 1;
}

/* Đưa vào reg địa chỉ khung của phạm vi cách phạm vi hiện tại level mức
 * (đi theo liên kết tĩnh). Trả về thanh ghi chứa địa chỉ khung đó. */
static Register genFrameBase(int level, Register reg) {
  if (level == 0) return R_FP;
  useStaticLinks(level);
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
  VarInfo* info;
  Scope* scope = symtab->currentScope;

  if (!isGlobalScope(scope)) return;
  for (node = scope->objList; node != NULL; node = node->next) {
    var = node->object;
    if (var->kind != OBJ_VARIABLE) continue;
    if (globalCount >= MAX_GLOBALS) codegenError("too many global variables");
    globalObjs[globalCount] = var;
    info = varInfo(var);
    if (isBranchLabel(var->name))
      sprintf(globalLabels[globalCount], "%s_", var->name);
    else strcpy(globalLabels[globalCount], var->name);
    /* biến nằm trong thanh ghi không chiếm chỗ trong .data */
    globalSizes[globalCount] = (info->reg != R_NONE) ? 0 :
      sizeOfType(var->varAttrs->type) * WORD_SIZE;
    globalOffsets[globalCount] = (globalCount == 0) ? 0 :
      globalOffsets[globalCount - 1] + globalSizes[globalCount - 1];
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

/******************* thu thập thông tin, cấp phát thanh ghi ******************************/

static int isArrayLValue(Object* lvalue);

static void describeVariable(Object* obj, int proc, int paramIndex, int offset) {
  VarInfo* info = varInfo(obj);
  info->isScalar = !isArrayLValue(obj);
  info->proc = proc;
  info->paramIndex = paramIndex;
  info->isReturnValue = (obj->kind == OBJ_FUNCTION);
  info->offset = offset;
}

/* Lượt 1: ghi lại các biến của khối hiện tại */
static void describeBlock(void) {
  Scope* scope = symtab->currentScope;
  Object* owner = scope->owner;
  ObjectNode* node;
  Object* obj;
  int proc = MAIN_PROC, params = 0;

  if (owner->kind != OBJ_PROGRAM) proc = ownerAddress(owner);
  for (node = scope->objList; node != NULL; node = node->next) {
    obj = node->object;
    if (obj->kind == OBJ_PARAMETER)
      describeVariable(obj, proc, params++, slotOffset(PARAMETER_OFFSET(obj)));
    else if (obj->kind == OBJ_VARIABLE)
      describeVariable(obj, proc, -1, slotOffset(VARIABLE_OFFSET(obj)));
  }
  if (owner->kind == OBJ_FUNCTION)
    describeVariable(owner, proc, -1, slotOffset(returnValueIndex(scope)));
  procInfos[proc].paramCount = params;
}

/* Ghi nhận một lần đọc/ghi biến ở phạm vi cách hiện tại level mức,
 * trả về thanh ghi của biến (R_NONE nếu ở bộ nhớ) */
static Register useVariable(Object* obj, int level) {
  VarInfo* info = varInfo(obj);
  info->uses ++;
  if (level > 0) info->inMemory = 1;
  return info->reg;
}

static int wantsRegister(VarInfo* v) {
  return v->isScalar && !v->inMemory && v->uses > 0 && v->reg == R_NONE;
}

/* Thủ tục lá không gọi ai nên dùng được mọi thanh ghi t, a còn thừa mà không phải cất */
static void allocateLeaf(int proc) {
  ProcInfo* p = &procInfos[proc];
  int isFree[R_NONE + 1] = {0};
  VarInfo *v, *best;
  int i, r;

  for (i = p->maxTemps; i < MAX_TEMP_REGS; i++) isFree[tempReg(i)] = 1;
  for (i = p->paramCount; i < MAX_ARG_REGS; i++) isFree[argReg(i)] = 1;
  for (i = 0; i < varInfoCount; i++) {
    v = &varInfos[i];
    if (!v->isScalar || v->proc != proc || v->paramIndex < 0) continue;
    if (v->paramIndex >= MAX_ARG_REGS) return;          /* genBlockEntry sẽ báo lỗi */
    r = argReg(v->paramIndex);
    if (v->uses == 0 && !v->inMemory) isFree[r] = 1;    /* tham số không dùng tới */
    else if (wantsRegister(v) && !(p->hasEcall && (r == R_A0 || r == R_A7)))
      v->reg = (Register) r;                            /* giữ nguyên chỗ */
  }
  if (p->hasEcall) isFree[R_A0] = isFree[R_A7] = 0;

  while (1) {
    best = NULL;
    for (i = 0; i < varInfoCount; i++) {
      v = &varInfos[i];
      if (v->proc == proc && wantsRegister(v) && (best == NULL || v->uses > best->uses))
        best = v;
    }
    if (best == NULL) return;
    if (best->isReturnValue && isFree[R_A0]) r = R_A0;
    else
      /* a0 xét sau cùng, để dành cho giá trị trả về */
      for (r = R_A7; r >= R_T0; r--)
        if (isFree[r] && r != R_A0) break;
    if (r < R_T0) {
      if (!isFree[R_A0]) return;
      r = R_A0;
    }
    isFree[r] = 0;
    best->reg = (Register) r;
  }
}

/* Biến dùng nhiều nhất của proc còn chờ cấp thanh ghi, NULL nếu không có */
static VarInfo* mostUsed(int proc, int minUses) {
  VarInfo *v, *best = NULL;
  int i;
  for (i = 0; i < varInfoCount; i++) {
    v = &varInfos[i];
    if (v->proc == proc && wantsRegister(v) && v->uses >= minUses &&
        (best == NULL || v->uses > best->uses))
      best = v;
  }
  return best;
}

/* Cấp các thanh ghi s first..last cho biến của proc, trả về số lệnh tiết kiệm được.
 * Mỗi biến phải trả cost lệnh (cất, khôi phục hoặc khởi tạo thanh ghi). */
static int allocateSaved(int proc, int first, int last, int cost, int minUses) {
  VarInfo* v;
  int r, gain = 0;
  for (r = first; r <= last && (v = mostUsed(proc, minUses)) != NULL; r++) {
    v->reg = (Register) (R_S1 + r - 1);
    gain += v->uses - cost;
  }
  return gain;
}

/* s1..s<n> cho biến toàn cục, các thanh ghi s còn lại cho biến cục bộ */
static int splitSaved(int n) {
  int i, gain = allocateSaved(MAIN_PROC, 1, n, 1, 1);
  for (i = 0; i < procCount; i++)
    gain += allocateSaved(i, n + 1, MAX_SAVED_REGS, 2, 3);
  return gain;
}

static void releaseSaved(void) {
  int i;
  for (i = 0; i < varInfoCount; i++)
    if (varInfos[i].reg >= R_S1 && varInfos[i].reg <= R_S11) varInfos[i].reg = R_NONE;
}

/* Giữa hai lượt: chọn thanh ghi cho biến */
void allocateRegisters(void) {
  int i, n, gain, bestGain = -1;

  for (i = 0; i < procCount; i++)
    if (!procInfos[i].hasCall) allocateLeaf(i);

  for (n = 0; n <= MAX_SAVED_REGS; n++) {
    gain = splitSaved(n);
    releaseSaved();
    if (gain > bestGain) {
      bestGain = gain;
      globalRegCount = n;
    }
  }
  splitSaved(globalRegCount);
}

/******************* biến, tham số, giá trị trả về ******************************/

void genVariableAddress(Object* var) {
  Register r, base;
  int offset;
  varInfo(var)->inMemory = 1;
  if (isGlobalScope(VARIABLE_SCOPE(var))) {
    r = pushReg();
    base = genGlobalBase(var, r, &offset);
    if (base != r) emitI(codeBlock, OP_ADDI, r, base, offset);
  } else genSlotAddress(computeNestedLevel(VARIABLE_SCOPE(var)), variableOffset(var));
}

void genVariableValue(Object* var) {
  Register r, base;
  int offset;
  int isGlobal = isGlobalScope(VARIABLE_SCOPE(var));
  int level = isGlobal ? 0 : computeNestedLevel(VARIABLE_SCOPE(var));

  r = useVariable(var, level);
  if (r != R_NONE) pushOperand(r);
  else if (isGlobal) {
    r = pushReg();
    base = genGlobalBase(var, r, &offset);
    emitLw(codeBlock, r, offset, base);
  } else genSlotValue(level, variableOffset(var));
}

void genVariableStore(Object* var) {
  Register v, base;
  int offset;
  int isGlobal = isGlobalScope(VARIABLE_SCOPE(var));
  int level = isGlobal ? 0 : computeNestedLevel(VARIABLE_SCOPE(var));

  v = useVariable(var, level);
  if (isGlobal && !isGlobalScope(symtab->currentScope)) varInfo(var)->writtenInProc = 1;
  if (v != R_NONE) genMoveTop(v);
  else if (isGlobal) {
    v = valueReg();
    /* chỉ cần thanh ghi tạm khi biến nằm ngoài tầm của gp */
    if (fitsImm(globalOffsets[globalIndex(var)])) base = R_NONE;
    else base = scratchReg(v);
    base = genGlobalBase(var, base, &offset);
    emitSw(codeBlock, v, offset, base);
    top--;
  } else genSlotStore(level, variableOffset(var));
}

/* Đưa nội dung ô của tham số lên đỉnh */
static void genParameterSlot(Object* param) {
  int level = computeNestedLevel(PARAMETER_SCOPE(param));
  Register r = useVariable(param, level);
  if (r != R_NONE) pushOperand(r);
  else genSlotValue(level, slotOffset(PARAMETER_OFFSET(param)));
}

/* tham trị: địa chỉ ô trong khung; tham biến: địa chỉ cất trong ô */
void genParameterAddress(Object* param) {
  if (param->paramAttrs->kind == PARAM_REFERENCE) genParameterSlot(param);
  else {
    varInfo(param)->inMemory = 1;
    genSlotAddress(computeNestedLevel(PARAMETER_SCOPE(param)),
                   slotOffset(PARAMETER_OFFSET(param)));
  }
}

/* nội dung ô trong khung (với tham biến là địa chỉ, cần genLoadIndirect để lấy giá trị) */
void genParameterValue(Object* param) {
  genParameterSlot(param);
}

void genParameterStore(Object* param) {
  int level = computeNestedLevel(PARAMETER_SCOPE(param));
  int offset = slotOffset(PARAMETER_OFFSET(param));
  Register reg = useVariable(param, level);
  Register v, a, base;

  if (param->paramAttrs->kind == PARAM_VALUE) {
    if (reg != R_NONE) genMoveTop(reg);
    else genSlotStore(level, offset);
  } else {
    v = valueReg();
    a = reg;
    if (a == R_NONE) {
      a = scratchReg(v);
      base = genFrameBase(level, a);
      emitLw(codeBlock, a, offset, base);     /* a = địa chỉ của biến thực sự */
    }
    emitSw(codeBlock, v, 0, a);
    top--;
  }
}

void genReturnValueAddress(Object* func) {
  Scope* scope = func->funcAttrs->scope;
  varInfo(func)->inMemory = 1;
  genSlotAddress(computeNestedLevel(scope), slotOffset(returnValueIndex(scope)));
}

void genReturnValueValue(Object* func) {
  Scope* scope = func->funcAttrs->scope;
  int level = computeNestedLevel(scope);
  Register r = useVariable(func, level);
  if (r != R_NONE) pushOperand(r);
  else genSlotValue(level, slotOffset(returnValueIndex(scope)));
}

void genReturnValueStore(Object* func) {
  Scope* scope = func->funcAttrs->scope;
  int level = computeNestedLevel(scope);
  Register r = useVariable(func, level);
  if (r != R_NONE) genMoveTop(r);
  else genSlotStore(level, slotOffset(returnValueIndex(scope)));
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
      emitLw(codeBlock, r, 0, operands[top - 2].reg);
    } else genVariableValue(lvalue);
    break;
  case OBJ_PARAMETER:
    genParameterValue(lvalue);
    if (lvalue->paramAttrs->kind == PARAM_REFERENCE) genLoadIndirect();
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
      v = valueReg();
      emitSw(codeBlock, v, 0, operands[top - 2].reg);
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

/* Thủ tục có cần khung không: thủ tục lá mà mọi biến đều ở thanh ghi t, a thì không */
static int needsFrame(int proc) {
  VarInfo* v;
  int i;
  if (procInfos[proc].hasCall || procInfos[proc].usesLink) return 1;
  for (i = 0; i < varInfoCount; i++) {
    v = &varInfos[i];
    if (v->proc != proc) continue;
    if (v->inMemory || (v->reg == R_NONE && v->uses > 0)) return 1;
    if (v->reg != R_NONE && v->reg >= R_S1) return 1;
  }
  return 0;
}

/* Nạp địa chỉ .data vào gp, khởi tạo biến toàn cục nằm trong thanh ghi */
static void genMainEntry(void) {
  int i;
  for (i = 0; i < globalCount; i++)
    if (globalSizes[i] > 0) {
      emitLa(codeBlock, R_GP, globalLabels[i]);
      break;
    }
  for (i = 0; i < globalRegCount; i++)
    emitLi(codeBlock, (Register) (R_S1 + i), 0);
}

/* Đầu thân chương trình chính / thủ tục / hàm */
void genBlockEntry(void) {
  Scope* scope = symtab->currentScope;
  Object* owner = scope->owner;
  ObjectNode* node;
  VarInfo* v;
  int proc, frame, i;

  if (collecting) describeBlock();
  if (owner->kind == OBJ_PROGRAM) {
    codeBlock = mainBlock;
    genLabel("main");
    genMainEntry();
    return;
  }

  proc = ownerAddress(owner);
  frame = frameBytes(scope);
  genLabel(procLabels[proc]);
  /* prologue */
  if (needsFrame(proc)) {
    emitI(codeBlock, OP_ADDI, R_SP, R_SP, -frame);
    if (procInfos[proc].hasCall) emitSw(codeBlock, R_RA, frame - WORD_SIZE, R_SP);
    emitSw(codeBlock, R_FP, frame - 2 * WORD_SIZE, R_SP);
    emitI(codeBlock, OP_ADDI, R_FP, R_SP, frame);
    if (procInfos[proc].usesLink)
      emitSw(codeBlock, R_T6, slotOffset(STATIC_LINK_INDEX), R_FP);
  }
  /* biến ở thanh ghi s: cất giá trị cũ của s vào ô của biến */
  for (i = 0; i < varInfoCount; i++) {
    v = &varInfos[i];
    if (v->proc == proc && v->reg != R_NONE && v->reg >= R_S1)
      emitSw(codeBlock, v->reg, v->offset, R_FP);
  }
  /* đưa tham số về chỗ của nó; tham số không dùng tới thì bỏ */
  for (node = ownerParams(owner), i = 0; node != NULL; node = node->next, i++) {
    if (i >= MAX_ARG_REGS) codegenError("too many parameters (at most 8)");
    v = varInfo(node->object);
    if (v->reg == R_NONE) {
      if (v->inMemory || v->uses > 0) emitSw(codeBlock, argReg(i), v->offset, R_FP);
    } else if (v->reg != argReg(i)) emitMv(codeBlock, v->reg, argReg(i));
  }
}

/* epilogue của thủ tục */
void genEpilogueProcedure(void) {
  int proc = ownerAddress(symtab->currentScope->owner);
  VarInfo* v;
  int i;

  if (needsFrame(proc)) {
    for (i = 0; i < varInfoCount; i++) {
      v = &varInfos[i];
      if (v->proc == proc && v->reg != R_NONE && v->reg >= R_S1)
        emitLw(codeBlock, v->reg, v->offset, R_FP);
    }
    if (procInfos[proc].hasCall) emitLw(codeBlock, R_RA, -WORD_SIZE, R_FP);
    emitMv(codeBlock, R_SP, R_FP);
    emitLw(codeBlock, R_FP, -2 * WORD_SIZE, R_FP);
  }
  emitRet(codeBlock);
}

/* epilogue của hàm: giá trị trả về đặt vào a0 */
void genEpilogueFunction(void) {
  VarInfo* v = varInfo(symtab->currentScope->owner);
  if (v->reg != R_NONE) {
    if (v->reg != R_A0) emitMv(codeBlock, R_A0, v->reg);
  } else if (v->inMemory || v->uses > 0)
    emitLw(codeBlock, R_A0, v->offset, R_FP);
  else emitLi(codeBlock, R_A0, 0);           /* hàm không gán giá trị trả về */
  genEpilogueProcedure();
}

/******************* lời gọi thủ tục, hàm ******************************/

/* Toán hạng i đang chờ có bị mất hoặc bị đổi sau lời gọi không. Thanh ghi s của biến
 * cục bộ được thủ tục được gọi khôi phục; biến toàn cục chỉ đổi nếu có thủ tục gán nó. */
static int isChangedByCall(int i) {
  int k;
  Register r = operands[i].reg;
  if (isTemp(i)) return 1;
  for (k = 0; k < globalCount; k++)
    if (varInfo(globalObjs[k])->reg == r) return varInfo(globalObjs[k])->writtenInProc;
  return 0;
}

/* Trước khi tính đối số: cất các toán hạng, thanh ghi a đang dùng vào ngăn xếp */
void genCallBegin(void) {
  int n = argTop;
  int i, k = 0;

  if (callDepth >= MAX_CALL_DEPTH) codegenError("calls nested too deeply");
  currentProc()->hasCall = 1;
  callStack[callDepth].top = top;
  callStack[callDepth].argTop = argTop;

  for (i = 0; i < top; i++) n += isChangedByCall(i);
  if (n > 0) emitI(codeBlock, OP_ADDI, R_SP, R_SP, -n * WORD_SIZE);
  for (i = 0; i < top; i++) {
    if (isChangedByCall(i)) {
      emitSw(codeBlock, operands[i].reg, k++ * WORD_SIZE, R_SP);
      operands[i].reg = tempReg(i);        /* sau lời gọi, giá trị được nạp vào t<i> */
    }
    callStack[callDepth].operands[i] = operands[i];
  }
  for (i = 0; i < argTop; i++)
    emitSw(codeBlock, argReg(i), k++ * WORD_SIZE, R_SP);
  callDepth ++;
  top = 0;
  argTop = 0;
}

/* Sau jal: nạp lại những gì đã cất, lấy kết quả (nếu có) */
void genCallEnd(int hasResult) {
  int i, k = 0;

  callDepth --;
  top = callStack[callDepth].top;
  argTop = callStack[callDepth].argTop;
  for (i = 0; i < top; i++) operands[i] = callStack[callDepth].operands[i];

  /* a0 sắp bị nạp lại thì phải lấy kết quả ra trước */
  if (hasResult && argTop > 0) emitMv(codeBlock, useTemp(top), R_A0);
  for (i = 0; i < top; i++)
    if (isTemp(i)) emitLw(codeBlock, tempReg(i), k++ * WORD_SIZE, R_SP);
  for (i = 0; i < argTop; i++)
    emitLw(codeBlock, argReg(i), k++ * WORD_SIZE, R_SP);
  if (k > 0) emitI(codeBlock, OP_ADDI, R_SP, R_SP, k * WORD_SIZE);
  if (hasResult) {
    if (argTop == 0) emitMv(codeBlock, useTemp(top), R_A0);
    pushReg();
  }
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
  useStaticLinks(level);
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
  if (hasStaticLink(scope) && (collecting || scopeInfo(scope)->usesLink))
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
  if (hasStaticLink(scope) && (collecting || scopeInfo(scope)->usesLink))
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
  emitLabel(codeBlock, l);
}

void genSyscall(int v) {
  currentProc()->hasEcall = 1;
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
  return emitJ(codeBlock, name);
}

void updateJ(Instruction* jmp, CodeAddress label) {
  sprintf(jmp->sym, "L%d", label);
}

/******************* biểu thức ******************************/

void genLoadConstant(WORD constant) {
  genLi(pushReg(), constant);
}

/* đỉnh = mem[đỉnh] */
void genLoadIndirect(void) {
  Register address = topReg();
  emitLw(codeBlock, resultReg(), 0, address);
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
  Register r, s;
  int c;

  if (takeConstant(top - 1, &c)) {
    genLi(resultReg(), wrapMul(c, bytes));
    return;
  }
  r = topReg();
  while ((1 << shift) < bytes) shift++;
  if ((1 << shift) == bytes) {
    emitI(codeBlock, OP_SLLI, resultReg(), r, shift);
  } else {
    s = useTemp(top);
    genLi(s, bytes);
    emitR(codeBlock, OP_MUL, resultReg(), r, s);
  }
}

/* Các phép toán hai ngôi: toán hạng phải là hằng (lệnh cuối là li) thì dùng dạng
 * tức thời; cả hai đều là hằng thì tính luôn. Toán hạng trái là hằng, toán hạng phải
 * là biến ở thanh ghi thì lệnh cuối là li của toán hạng trái: phép giao hoán thì đổi chỗ.
 * Sau popReg, toán hạng trái là operands[top-1], toán hạng phải là operands[top]. */
static int takeLeftConstant(int* c) {
  return !isTemp(top) && takeConstant(top - 1, c);
}

/* đỉnh = a + c */
static void genAddConstant(Register a, int c) {
  if (c == 0) operands[top - 1].reg = a;
  else if (fitsImm(c)) emitI(codeBlock, OP_ADDI, resultReg(), a, c);
  else {
    genLi(tempReg(top), c);
    emitR(codeBlock, OP_ADD, resultReg(), a, tempReg(top));
  }
}

void genAdd(void) {
  Register b = popReg();
  Register a = topReg();
  int x, y;
  if (takeConstant(top, &y)) {
    if (takeConstant(top - 1, &x)) genLi(resultReg(), wrapAdd(x, y));
    else genAddConstant(a, y);
  } else if (takeLeftConstant(&x)) genAddConstant(b, x);
  else emitR(codeBlock, OP_ADD, resultReg(), a, b);
}

void genSub(void) {
  Register b = popReg();
  Register a = topReg();
  int x, y;
  if (takeConstant(top, &y)) {
    if (takeConstant(top - 1, &x)) { genLi(resultReg(), wrapSub(x, y)); return; }
    if (y == 0) return;
    if (y >= -IMM_MAX && y <= -IMM_MIN) { genAddi(-y); return; }
    genLi(b, y);
  } else if (takeLeftConstant(&x)) {
    if (x == 0) a = R_ZERO;
    else genLi(a, x);
  }
  emitR(codeBlock, OP_SUB, resultReg(), a, b);
}

/* đỉnh = a * c */
static void genMulConstant(Register a, int c) {
  int k = log2Exact(c);
  if (c == 0) genLi(resultReg(), 0);
  else if (c == 1) operands[top - 1].reg = a;
  else if (k > 0) emitI(codeBlock, OP_SLLI, resultReg(), a, k);
  else {
    genLi(tempReg(top), c);
    emitR(codeBlock, OP_MUL, resultReg(), a, tempReg(top));
  }
}

void genMul(void) {
  Register b = popReg();
  Register a = topReg();
  int x, y;
  if (takeConstant(top, &y)) {
    if (takeConstant(top - 1, &x)) genLi(resultReg(), wrapMul(x, y));
    else genMulConstant(a, y);
  } else if (takeLeftConstant(&x)) genMulConstant(b, x);
  else emitR(codeBlock, OP_MUL, resultReg(), a, b);
}

void genDiv(void) {
  Register b = popReg();
  Register a = topReg();
  int x, y;
  if (takeConstant(top, &y)) {
    if (y == 1) return;
    if (y == 0) b = R_ZERO;           /* chia cho 0: để lúc chạy quyết định */
    else if (takeConstant(top - 1, &x)) {
      genLi(resultReg(), (y == -1) ? wrapSub(0, x) : x / y);
      return;
    } else genLi(b, y);
  }
  emitR(codeBlock, OP_DIV, resultReg(), a, b);
}

void genNeg(void) {
  Register r = topReg();
  int x;
  if (takeConstant(top - 1, &x)) genLi(r, wrapSub(0, x));
  else emitNeg(codeBlock, resultReg(), r);
}

/* So sánh hai giá trị ở đỉnh rồi rẽ nhánh; hằng 0 dùng thanh ghi zero */
static Instruction* genBranch(OpCode op) {
  Register b = popReg();
  Register a = popReg();
  int x, y;
  int constB = takeConstant(top + 1, &y);
  if ((constB || !isTemp(top + 1)) && takeConstant(top, &x)) {
    if (x == 0) a = R_ZERO;
    else genLi(a, x);
  }
  if (constB) {
    if (y == 0) b = R_ZERO;
    else genLi(b, y);
  }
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
  emitI(codeBlock, OP_ADDI, resultReg(), r, imm);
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

/* Bỏ mã của lượt thu thập, đưa các bộ đếm về đầu để dịch lượt 2 */
void resetCodeBuffer(void) {
  mainBlock->codeCount = 0;
  subBlock->codeCount = 0;
  codeBlock = subBlock;
  top = 0;
  argTop = 0;
  callDepth = 0;
  labelCount = 0;
  globalCount = 0;
  procCount = 0;
  collecting = 0;
}

/* Gọi một lần sau khi dịch xong (mọi nhãn nhảy đã được điền) */
void optimizeCodeBuffer(void) {
  trackValues(mainBlock, globalRegCount);
  trackValues(subBlock, globalRegCount);
  removeDeadInits(mainBlock, globalRegCount);
  /* không lệnh nào dùng gp thì bỏ "la gp, ..." ở đầu main */
  if (!usesRegister(mainBlock, R_GP) && !usesRegister(subBlock, R_GP))
    removeWrites(mainBlock, R_GP);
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
    if (globalSizes[i] == 0) continue;          /* biến nằm trong thanh ghi */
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
  free(varInfos);
  varInfos = NULL;
  varInfoCount = 0;
}

int serialize(char* fileName) {
  FILE* f;

  f = fopen(fileName, "w");
  if (f == NULL) return IO_ERROR;
  writeProgram(f);
  fclose(f);
  return IO_SUCCESS;
}
