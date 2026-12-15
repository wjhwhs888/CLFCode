// CLFImageInput.hpp — 多模态图片输入基础能力（v2.4 §4.1）
//
// 归属 CLFTypes：仅依赖标准库 + CLFTypes，不含 UI/网络/core 依赖。
// M1 只提供纯函数能力（探测/编码/发送副本裁剪/请求预算）；
// read_file 分支、executor 注入、协议展开、落库恢复与 /vision 在后续批次接入。
//
// example:
//   CLFImageRef ref;
//   std::string err;
//   if (CLFImageInput::probe(path, ref, err)) {
//       std::string dataUrl;
//       CLFImageInput::loadAsDataUrl(ref, dataUrl, err);
//   }

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "CLFTypes/CLFTypes.hpp"

namespace CLF::CLFCore {

// v2.4 §4.11：最终成功请求实际保留的图片清单项。m_captureTag 只来自 ref 的
// 宿主 transient 字段（普通图片为零）；不持久化/不序列化。
struct CLFImageDeliveryManifestItem {
    CLFImageRef m_ref;
    std::string m_toolCallId;
    CLFCuaCaptureTag m_captureTag{};
};

struct CLFImageDeliveryManifest {
    std::vector<CLFImageDeliveryManifestItem> m_items;

    bool empty() const { return m_items.empty(); }
};

// v2.4 §4.11：交付观察者（产品 CUA Manager 后续实现；AgentLoop 不反向依赖 CUA）。
// 回调在 AgentLoop 工作线程回合同步路径调用，不持久化、不拥有。
enum class CLFImageTurnEndReason {
    Normal, Error, Interrupted, Exception, Concluded, WrapUp
};

class ICLFImageDeliveryObserver {
public:
    virtual ~ICLFImageDeliveryObserver() = default;
    virtual void onImagesDelivered(const CLFImageDeliveryManifest& manifest,
                                   std::uint64_t responseId) = 0;
    virtual void onResponseFinished(std::uint64_t responseId) = 0;
    virtual void onTurnEnded(CLFImageTurnEndReason reason) = 0;
};

class CLFImageInput {
public:
    // 发送预算常量（v2.4 §3.5 / §4.5）。原始准入与 encoded 发送预算是两道门：
    // kMaxRawImageBytes 只用于 read_file 原始文件大小；其余按 data URL 编码后字节。
    static constexpr std::size_t kMaxImagesPerRequest = 4;
    static constexpr std::uintmax_t kMaxRawImageBytes = 10ull * 1024 * 1024;
    static constexpr std::uintmax_t kMaxEncodedImageBytes = 10ull * 1024 * 1024;
    static constexpr std::uintmax_t kMaxTotalEncodedImageBytes = 20ull * 1024 * 1024;
    static constexpr int kImageTokenEstimate = 1024;

    // 按内容魔数识别 PNG/JPEG/GIF/WebP，并填 path/mime/sizeBytes。
    // 扩展名不参与判定；非图片或读取失败返回 false（error 说明原因）。
    // m_source 留空，由宿主按实际工具身份赋值；m_cuaCaptureTag 保持默认零。
    static bool probe(const std::string& pathUtf8, CLFImageRef& out, std::string& error);

    // 读取文件为 data:<mime>;base64,... ；失败返回 false 且 outDataUrl 清空。
    static bool loadAsDataUrl(const CLFImageRef& ref, std::string& outDataUrl,
                              std::string& error);

    // 只改发送副本，不改 context 原件：
    //   textOnly=true → 所有图片清空，每个原带图消息追加一次
    //                   "\n[图片已省略: 当前模型不支持图片输入]"；
    //   否则从后往前定位第 rounds 个 role=="user" 消息，其之前的全部图片清空，
    //   每张图在原消息 m_content 末尾追加 "\n[图片已省略: <path>]"。
    // rounds<=0 视为清空全部；图片为空的消息不追加占位（幂等）。
    static void applyHistoryPolicy(std::vector<CLFMessage>& messages, int rounds,
                                   bool textOnly);

    // 请求级 encoded 预算：单图 encoded >10MiB 单独降级；从最旧开始降级直到
    // 图片数<=4 且 encoded 总量<=20MiB。降级 = 从 m_images 移除 +
    // 在所属消息 m_content 追加 "\n[图片已省略: <path>]"。
    static void applyRequestBudget(std::vector<CLFMessage>& messages);

    // 标准 Base64（RFC 4648，+/，= 填充）。公开仅供编码实现与 qa。
    static std::string encodeBase64(const std::string& bytes);
};

} // namespace CLF::CLFCore
