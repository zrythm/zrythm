// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <stdexcept>
#include <string>
#include <typeinfo>

#include "dsp/graph_node.h"
#include "dsp/processable_reference.h"
#include "utils/uuid_identifiable_object.h"
#include "utils/uuid_reference.h"

#include <QObject>

namespace zrythm::dsp
{

utils::UuidReference
acquire_processable_reference (graph::IProcessable &processable)
{
  const auto * object =
    dynamic_cast<const utils::UuidIdentifiableObject *> (&processable);
  auto * registry = object == nullptr ? nullptr : object->owning_registry ();
  if (registry == nullptr)
    {
      const auto * qobject = dynamic_cast<const QObject *> (&processable);
      throw std::runtime_error (
        std::string ("a processable of the graph is not a registered object: ")
        + std::string (processable.get_node_name ().view ()) + " ("
        + (qobject != nullptr ? qobject->metaObject ()->className ()
                              : typeid (processable).name ())
        + ")");
    }
  return utils::UuidReference (object->raw_uuid (), *registry);
}

}
