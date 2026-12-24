/* Tối ưu trên mã đã sinh: theo dõi giá trị (value tracking) trong khối cơ bản.
 *
 * Mỗi giá trị có một số hiệu; hai nơi cùng số hiệu thì chắc chắn chứa cùng giá trị.
 *   regValue[r] : số hiệu giá trị đang nằm trong thanh ghi r
 *   slots[]     : số hiệu giá trị của các ô nhớ off(gp), off(fp) đã biết
 *   consts[]    : số hiệu của các hằng đã gặp
 * Bảng được xoá khi gặp nhãn; jal chỉ giữ lại các thanh ghi s của biến cục bộ. sw qua con trỏ chỉ xoá slots[], vì thanh ghi
 * không bị ảnh hưởng.
 */

#include "optimizer.h"

#define MAX_SLOTS 64
#define MAX_CONSTS 64
#define SERVICE_WRITEI 1
#define SERVICE_WRITEC 11

static int nextValue;
static int regValue[R_NONE + 1];

static struct { Register base; int offset; int value; } slots[MAX_SLOTS];
static int slotCount;

static int globalRegCount;          /* s1..s<globalRegCount> giữ biến toàn cục */

static struct { int constant; int value; } consts[MAX_CONSTS];
static int constCount;

static int newValue(void) { return nextValue++; }

static int constantValue(int c) {
  int i;
  for (i = 0; i < constCount; i++)
    if (consts[i].constant == c) return consts[i].value;
  if (constCount == MAX_CONSTS) return newValue();   /* bảng đầy: coi như chưa biết */
  consts[constCount].constant = c;
  consts[constCount].value = newValue();
  return consts[constCount++].value;
}

static int isConstantValue(int value, int* c) {
  int i;
  for (i = 0; i < constCount; i++)
    if (consts[i].value == value) {
      *c = consts[i].constant;
      return 1;
    }
  return 0;
}

static void forgetAll(void) {
  int r;
  nextValue = 0;
  slotCount = 0;
  constCount = 0;
  for (r = 0; r <= R_NONE; r++) regValue[r] = newValue();
  regValue[R_ZERO] = constantValue(0);
}

/* Sau jal: thủ tục được gọi có thể đổi bộ nhớ, t, a và biến toàn cục trong s */
static void forgetAfterCall(void) {
  int r;
  slotCount = 0;
  regValue[R_RA] = newValue();
  for (r = R_T0; r < R_S1 + globalRegCount; r++) regValue[r] = newValue();
}

static int findSlot(Register base, int offset) {
  int i;
  for (i = 0; i < slotCount; i++)
    if (slots[i].base == base && slots[i].offset == offset) return i;
  return -1;
}

static void setSlot(Register base, int offset, int value) {
  int i = findSlot(base, offset);
  if (i < 0) {
    if (slotCount == MAX_SLOTS) return;              /* bảng đầy: không ghi nhớ */
    i = slotCount++;
  }
  slots[i].base = base;
  slots[i].offset = offset;
  slots[i].value = value;
}

static void setRegister(Register rd, int value) {
  int i = 0;
  regValue[rd] = value;
  if (rd != R_GP && rd != R_FP) return;
  /* thanh ghi nền đổi thì các ô tính theo nó không còn đúng */
  while (i < slotCount)
    if (slots[i].base == rd) slots[i] = slots[--slotCount];
    else i++;
}

static Register findRegister(int value) {
  int r;
  for (r = 0; r < R_NONE; r++)
    if (regValue[r] == value) return (Register) r;
  return R_NONE;
}

/* Cập nhật trạng thái theo lệnh in; có thể đổi in thành lệnh rẻ hơn.
 * Trả về 0 nếu lệnh thừa. */
static int trackInstruction(Instruction* in) {
  int i, value, c;
  Register r;

  switch (in->op) {
  case OP_LABEL:
    forgetAll();
    return 1;

  case OP_JAL:
    forgetAfterCall();
    return 1;

  case OP_LI:
    value = constantValue(in->imm);
    if (regValue[in->rd] == value) return 0;
    setRegister(in->rd, value);
    return 1;

  case OP_MV:
    value = regValue[in->rs1];
    if (regValue[in->rd] == value) return 0;
    setRegister(in->rd, value);
    return 1;

  case OP_LW:
    if (in->rs1 != R_GP && in->rs1 != R_FP) {
      setRegister(in->rd, newValue());
      return 1;
    }
    i = findSlot(in->rs1, in->imm);
    if (i < 0) {
      value = newValue();
      r = in->rs1;
      if (in->rd != r) setSlot(r, in->imm, value);
      setRegister(in->rd, value);
      return 1;
    }
    value = slots[i].value;
    if (regValue[in->rd] == value) return 0;
    if (isConstantValue(value, &c))
      *in = makeInstruction(OP_LI, in->rd, R_NONE, R_NONE, c, NULL);
    else if ((r = findRegister(value)) != R_NONE)
      *in = makeInstruction(OP_MV, in->rd, r, R_NONE, 0, NULL);
    setRegister(in->rd, value);
    return 1;

  case OP_SW:
    if (in->rs1 == R_GP || in->rs1 == R_FP)
      setSlot(in->rs1, in->imm, regValue[in->rd]);
    else if (in->rs1 != R_SP)
      slotCount = 0;             /* qua con trỏ: có thể trúng ô bất kỳ */
    /* off(sp) là vùng cất thanh ghi, nằm ngoài các ô off(fp), off(gp) */
    return 1;

  case OP_ECALL:
    /* in ra không đổi thanh ghi nào; đọc vào chỉ đổi a0 */
    if (!isConstantValue(regValue[R_A7], &c) ||
        (c != SERVICE_WRITEI && c != SERVICE_WRITEC))
      setRegister(R_A0, newValue());
    return 1;

  case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV:
  case OP_ADDI: case OP_SLLI: case OP_LA: case OP_NEG:
    setRegister(in->rd, newValue());
    return 1;

  default:                       /* rẽ nhánh, j, ret: không đổi thanh ghi */
    return 1;
  }
}

void trackValues(CodeBlock* block, int globalRegs) {
  int i, n = 0;
  globalRegCount = globalRegs;
  forgetAll();
  for (i = 0; i < block->codeCount; i++)
    if (trackInstruction(&block->code[i]))
      block->code[n++] = block->code[i];
  block->codeCount = n;
}

static int readsRegister(Instruction* in, Register reg) {
  return in->rs1 == reg || in->rs2 == reg || (in->op == OP_SW && in->rd == reg);
}

int usesRegister(CodeBlock* block, Register reg) {
  int i;
  for (i = 0; i < block->codeCount; i++)
    if (readsRegister(&block->code[i], reg)) return 1;
  return 0;
}

/* Giá trị của reg ngay trước lệnh start chắc chắn không được đọc.
 * Chỉ xét đoạn mã chạy thẳng; gặp lệnh chuyển điều khiển thì coi như có đọc. */
static int isDeadAt(CodeBlock* block, int start, Register reg) {
  int i;
  Instruction* in;
  for (i = start; i < block->codeCount; i++) {
    in = &block->code[i];
    if (readsRegister(in, reg)) return 0;
    if (in->rd == reg) return 1;
    switch (in->op) {
    case OP_BEQ: case OP_BNE: case OP_BLT: case OP_BGE: case OP_BGT: case OP_BLE:
    case OP_J: case OP_JAL: case OP_RET:
      return 0;
    default:
      break;
    }
  }
  return 1;                      /* hết main: chương trình kết thúc */
}

void removeDeadInits(CodeBlock* block, int globalRegs) {
  int i, n = 0;
  int inInits = 1;               /* còn ở dãy lệnh khởi tạo đầu main */
  Instruction in;
  for (i = 0; i < block->codeCount; i++) {
    in = block->code[i];
    if (in.op != OP_LABEL && in.op != OP_LA &&
        !(in.op == OP_LI && in.rd >= R_S1 && in.rd < R_S1 + globalRegs))
      inInits = 0;
    if (inInits && in.op == OP_LI && isDeadAt(block, i + 1, in.rd)) continue;
    block->code[n++] = in;
  }
  block->codeCount = n;
}

void removeWrites(CodeBlock* block, Register reg) {
  int i, n = 0;
  for (i = 0; i < block->codeCount; i++)
    if (block->code[i].op != OP_LA || block->code[i].rd != reg)
      block->code[n++] = block->code[i];
  block->codeCount = n;
}
