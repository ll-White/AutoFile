#include "FaRequestId.h"

#include <QtCore/QUuid>

namespace FileAuto {
namespace Protocol {

QString FaRequestId::create()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

} // namespace Protocol
} // namespace FileAuto
