// qa_CLFCuaClient.cpp — CUA client 确定性 pending/tombstone 状态机（C-low 切片）
// 真实管道/Job/读线程/FakeClock 尚待后续；本测试仅验证 PT-05/06 的纯状态部分。

#include <boost/ut.hpp>

#include "CLFComputerUse/CLFCuaClient.hpp"

using namespace boost::ut;
using namespace CLF::CLFCua;

suite qa_CLFCuaClient = [] {
    "pending：allocateId 单调唯一；普通请求首个终态 Delivered，重复终态协议错，未知 id 错"_test = [] {
        CLFCuaPendingTable t;
        const auto a = t.allocateId();
        const auto b = t.allocateId();
        expect(a == 1u && b == 2u && a != b);
        expect(t.openOrdinary(a));
        expect(!t.openOrdinary(a));             // id 复用拒绝
        expect(t.activeOrdinaryCount() == 1u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::Delivered);
        expect(t.isActive(a) == false);
        expect(t.activeOrdinaryCount() == 0u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::DuplicateActiveTerminal);
        expect(t.terminalResponse(99999) == CLFCuaDelivery::UnknownId);
    };

    "pending：超时 tombstone 后迟到终态只吸收计数，不再 Delivered；幂等/未知超时拒绝"_test = [] {
        CLFCuaPendingTable t;
        const auto a = t.allocateId();
        expect(t.openOrdinary(a));
        expect(t.markTimedOut(a));
        expect(t.isTombstone(a));
        expect(t.isActive(a) == false);
        expect(t.activeOrdinaryCount() == 0u);
        expect(!t.markTimedOut(a));             // 已 tombstone 不可再超时
        expect(t.terminalResponse(a) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.lateAbsorbedCount() == 1u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.lateAbsorbedCount() == 2u);
        expect(!t.markTimedOut(777));
        expect(t.terminalResponse(777) == CLFCuaDelivery::UnknownId);
    };

    "cancel：独立 id B/target A；ack 只结算 B，A 仍活动且其终态独立；目标非法拒绝"_test = [] {
        CLFCuaPendingTable t;
        const auto a = t.allocateId();
        expect(t.openOrdinary(a));
        const auto b = t.allocateId();
        expect(t.openCancel(b, a));
        expect(t.activeOrdinaryCount() == 1u);
        expect(t.activeCancelCount() == 1u);
        expect(t.terminalResponse(b) == CLFCuaDelivery::CancelAck);
        expect(t.activeCancelCount() == 0u);
        expect(t.isActive(a));                   // cancel ack 不代替 A 终态
        expect(t.terminalResponse(a) == CLFCuaDelivery::Delivered);
        expect(t.terminalResponse(b) == CLFCuaDelivery::DuplicateActiveTerminal);
        // 目标不存在/已结算/是 cancel 自身均不能发起 cancel。
        const auto c = t.allocateId();
        expect(!t.openCancel(c, a));
        expect(!t.openCancel(c, 55555));
        const auto d = t.allocateId();
        expect(t.openCancel(d, b) == false);
        // cancel 自身超时也进 tombstone，迟到 ack 仅吸收。
        const auto e = t.allocateId();
        expect(t.openOrdinary(e));
        const auto f = t.allocateId();
        expect(t.openCancel(f, e));
        expect(t.markTimedOut(f));
        expect(t.terminalResponse(f) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.isActive(e));
    };
    "超时 tombstone 目标仍允许 openCancel；迟到终态只吸收，cancel ack 不交付到目标槽"_test = [] {
        CLFCuaPendingTable t;
        const auto a = t.allocateId();
        expect(t.openOrdinary(a));
        expect(t.markTimedOut(a));
        const auto b = t.allocateId();
        expect(t.openCancel(b, a));              // 父已本地超时，仍需 cancel 回收
        expect(t.activeCancelCount() == 1u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.lateAbsorbedCount() == 1u);
        expect(t.terminalResponse(b) == CLFCuaDelivery::CancelAck);
        expect(t.activeCancelCount() == 0u);
        expect(t.terminalResponse(a) == CLFCuaDelivery::TombstoneAbsorbed);
        expect(t.lateAbsorbedCount() == 2u);
    };
};

int main() {}
