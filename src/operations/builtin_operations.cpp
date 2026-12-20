// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "operations/app_operations.h"
#include "operations/arranger_object_operations.h"
#include "operations/arranger_object_queries.h"
#include "operations/arranger_operations.h"
#include "operations/builtin_operations.h"
#include "operations/chord_pad_operations.h"
#include "operations/clipboard_operations.h"
#include "operations/history_operations.h"
#include "operations/import_operations.h"
#include "operations/job_operations.h"
#include "operations/parameter_operations.h"
#include "operations/plugin_operations.h"
#include "operations/port_connection_operations.h"
#include "operations/project_operations.h"
#include "operations/selection_operations.h"
#include "operations/track_operations.h"
#include "operations/transaction_operations.h"
#include "operations/transport_operations.h"

namespace zrythm::operations
{

void
register_builtin_operations (OperationRegistry &registry)
{
  registry.register_operations (make_track_operations ());
  registry.register_operations (make_arranger_object_operations ());
  registry.register_operations (make_arranger_object_queries ());
  registry.register_operations (make_arranger_operations ());
  registry.register_operations (make_clipboard_operations ());
  registry.register_operations (make_transport_operations ());
  registry.register_operations (make_port_connection_operations ());
  registry.register_operations (make_parameter_operations ());
  registry.register_operations (make_plugin_operations ());
  registry.register_operations (make_chord_pad_operations ());
  registry.register_operations (make_history_operations ());
  registry.register_operations (make_transaction_operations ());
  registry.register_operations (make_app_operations ());
  registry.register_operations (make_selection_operations ());
  registry.register_operations (make_project_operations ());
  registry.register_operations (make_import_operations ());
  registry.register_operations (make_job_operations ());
}

} // namespace zrythm::operations
