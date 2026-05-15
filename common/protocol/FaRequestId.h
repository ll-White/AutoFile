#pragma once

#include <QtCore/QString>

namespace FileAuto {
namespace Protocol {

// 请求 ID 工具类：负责生成协议层可追踪的唯一 request_id。
class FaRequestId
{
public:
    // 生成一个新的请求 ID 字符串。
    static QString create();
};

} // 命名空间 Protocol
} // 命名空间 FileAuto
