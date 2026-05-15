#include "FaRequestId.h"

#include <QtCore/QUuid>

namespace FileAuto {
namespace Protocol {

QString FaRequestId::create()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

} // 命名空间 Protocol
} // 命名空间 FileAuto
