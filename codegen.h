/*
 * @copyright (c) 2008, Hedspi, Hanoi University of Technology
 * @author Huu-Duc Nguyen
 * @version 1.0
 */

#ifndef __CODEGEN_H__
#define __CODEGEN_H__

#include "symtab.h"
#include "instructions.h"

/* Khung của thủ tục/hàm (tính theo từ, 1 từ = 4 byte, so với fp):
 *   từ 0  : -4(fp)   ra
 *   từ 1  : -8(fp)   fp cũ (liên kết động)
 *   từ 2  : -12(fp)  liên kết tĩnh (chỉ có ở thủ tục lồng trong thủ tục/hàm khác)
 *   tiếp  :          giá trị trả về (chỉ có ở hàm)
 *   tiếp  :          tham số, rồi biến cục bộ
 * Biến của chương trình chính là biến toàn cục, đặt trong .data và được truy cập
 * qua gp (gp = địa chỉ biến đầu tiên, nạp một lần ở đầu main).
 *
 * Chương trình được dịch hai lượt: lượt 1 thu thập thông tin về biến, sau đó
 * allocateRegisters() chọn thanh ghi, lượt 2 sinh mã thật:
 *   - biến toàn cục đơn: một thanh ghi s cố định cho cả chương trình;
 *   - tham số, biến cục bộ, giá trị trả về của thủ tục lá: thanh ghi t, a;
 *   - của thủ tục khác: thanh ghi s, giá trị cũ của s được cất vào chính ô dành
 *     cho biến đó trong khung;
 *   - mảng, biến bị truyền var, biến bị thủ tục con dùng: bộ nhớ như trên.
 * Thủ tục lá không dùng ô nào trong khung thì không tạo khung.
 */
#define RESERVED_WORDS 2
#define WORD_SIZE 4
#define STATIC_LINK_INDEX RESERVED_WORDS

#define PROGRAM_SCOPE(prog) (prog->progAttrs->scope)

#define VARIABLE_OFFSET(var) (var->varAttrs->localOffset)
#define VARIABLE_SCOPE(var) (var->varAttrs->scope)

#define PARAMETER_OFFSET(param) (param->paramAttrs->localOffset)
#define PARAMETER_SCOPE(param) (param->paramAttrs->scope)

int computeNestedLevel(Scope* scope);
int hasStaticLink(Scope* scope);
void reserveFrameSlots(Object* owner);
void declareGlobalVariables(void);
CodeAddress newProcedureLabel(char* name);

void genVariableAddress(Object* var);
void genVariableValue(Object* var);
void genVariableStore(Object* var);

void genParameterAddress(Object* param);
void genParameterValue(Object* param);
void genParameterStore(Object* param);

void genReturnValueAddress(Object* func);
void genReturnValueValue(Object* func);
void genReturnValueStore(Object* func);

void genLValueAddress(Object* lvalue);
void genLValueValue(Object* lvalue);
void genLValueStore(Object* lvalue);
void genLValueFree(Object* lvalue);

void genBlockEntry(void);
void genEpilogueProcedure(void);
void genEpilogueFunction(void);

void genCallBegin(void);
void genCallEnd(int hasResult);
void genArgument(void);
void genStaticLink(int level);
void genPredefinedProcedureCall(Object* proc);
void genProcedureCall(Object* proc);
void genPredefinedFunctionCall(Object* func);
void genFunctionCall(Object* func);

void genEcall(void);
void genLi(Register rd, int v);
void genLabel(const char* l);
void genSyscall(int v);

CodeAddress genNewLabel(void);
Instruction* genJ(CodeAddress label);
void updateJ(Instruction* jmp, CodeAddress label);

void genLoadConstant(WORD constant);
void genLoadIndirect(void);
void genScale(int elementSize);
void genAdd(void);
void genAddi(int imm);
void genSub(void);
void genMul(void);
void genDiv(void);
void genNeg(void);
Instruction* genBeq(void);
Instruction* genBne(void);
Instruction* genBlt(void);
Instruction* genBge(void);
Instruction* genBgt(void);
Instruction* genBle(void);

int isPredefinedProcedure(Object* proc);
int isPredefinedFunction(Object* func);

void initCodeBuffer(void);
void allocateRegisters(void);
void resetCodeBuffer(void);
void optimizeCodeBuffer(void);
void printCodeBuffer(void);
void cleanCodeBuffer(void);

int serialize(char* fileName);

#endif
