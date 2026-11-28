// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "frontends/gui/backend/selection_source.h"
#include "frontends/gui/backend/unified_proxy_model.h"
#include "plugins/plugin_group.h"
#include "structure/arrangement/arranger_object.h"
#include "structure/arrangement/arranger_object_list_model.h"
#include "structure/tracks/track_collection.h"
#include "utils/enum_utils.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"
#include "utils/views.h"

#include <QScopedValueRollback>

#include "operations/param_types.h"

namespace zrythm::frontends::gui
{

namespace
{

using operations::ObjectRef;
using operations::SelectionScope;

/** The index of @p scope in the tables, or no value after a warning. */
std::optional<std::size_t>
scope_index_of (SelectionScope scope)
{
  if (!magic_enum::enum_contains (scope))
    {
      z_warning (
        "{} is not a selection scope", magic_enum::enum_integer (scope));
      return std::nullopt;
    }
  return static_cast<std::size_t> (scope);
}

/** Whether @p model is of the type that @p scope reads. */
bool
can_feed (SelectionScope scope, const QAbstractItemModel &model)
{
  switch (scope)
    {
    case SelectionScope::Timeline:
    case SelectionScope::MidiEditor:
    case SelectionScope::AutomationEditor:
    case SelectionScope::ChordEditor:
    case SelectionScope::AudioEditor:
      return qobject_cast<const UnifiedProxyModel *> (&model) != nullptr;
    case SelectionScope::Track:
      return qobject_cast<const structure::tracks::TrackCollection *> (&model)
             != nullptr;
    case SelectionScope::Plugin:
      return qobject_cast<const plugins::PluginGroup *> (&model) != nullptr;
    }
  std::unreachable ();
}

/** The registry UUID of @p object in the string form of reports. */
template <typename T>
std::string
registry_uuid (const T &object)
{
  return operations::uuid_to_string (type_safe::get (object.get_uuid ()));
}

/** The kind name of an arranger object type. */
std::string_view
kind_name (structure::arrangement::ArrangerObject::Type type)
{
  using Type = structure::arrangement::ArrangerObject::Type;
  switch (type)
    {
    case Type::MidiClip:
      return "midi_clip";
    case Type::AudioClip:
      return "audio_clip";
    case Type::ChordClip:
      return "chord_clip";
    case Type::AutomationClip:
      return "automation_clip";
    case Type::MidiControlEvent:
      return "midi_control_event";
    case Type::MidiNote:
      return "midi_note";
    case Type::ChordObject:
      return "chord_object";
    case Type::ScaleObject:
      return "scale_object";
    case Type::Marker:
      return "marker";
    case Type::AutomationPoint:
      return "automation_point";
    case Type::AudioSourceObject:
      return "audio_source_object";
    case Type::TempoObject:
      return "tempo_object";
    case Type::TimeSignatureObject:
      return "time_signature_object";
    }
  std::unreachable ();
}

/** The selected indexes of @p selection, top to bottom. */
QModelIndexList
selected_rows (const QItemSelectionModel &selection)
{
  auto indexes = selection.selectedIndexes ();
  std::ranges::sort (indexes, {}, &QModelIndex::row);
  return indexes;
}

/** Appends to @p items the arranger objects selected at @p indexes. */
void
append_arranger_objects (
  const QItemSelectionModel &selection,
  const QModelIndexList     &indexes,
  std::vector<ObjectRef>    &items)
{
  // the objects sit in the source models behind the unified model
  const auto * unified =
    qobject_cast<const UnifiedProxyModel *> (selection.model ());
  // addModel admits only a unified model to an arranger scope
  z_return_if_fail (unified != nullptr);
  items.append_range (
    indexes | std::views::transform ([unified] (auto &&index) {
      return unified->mapToSource (index)
        .data (
          structure::arrangement::ArrangerObjectListModel::ArrangerObjectPtrRole)
        .template value<structure::arrangement::ArrangerObject *> ();
    })
    | utils::views::filter_null | std::views::transform ([] (auto &&object) {
        return ObjectRef{
          .uuid = registry_uuid (*object),
          .kind = std::string (kind_name (object->type ()))
        };
      }));
}

/**
 * Appends to @p items, with the kind name @p kind, an object for each
 * of @p indexes that holds a UUID in the role @p role. A row with an
 * empty role holds no object, for example a nested plugin group.
 */
void
append_uuid_rows (
  const QModelIndexList  &indexes,
  int                     role,
  std::string_view        kind,
  std::vector<ObjectRef> &items)
{
  items.append_range (
    indexes | std::views::transform ([role] (auto &&index) {
      return utils::Utf8String::from_qstring (index.data (role).toString ());
    })
    | std::views::filter ([] (auto &&uuid) { return !uuid.empty (); })
    | std::views::transform ([kind] (auto &&uuid) {
        return ObjectRef{ .uuid = uuid.str (), .kind = std::string (kind) };
      }));
}

} // namespace

SelectionSource::SelectionSource (QObject * parent) : QObject (parent) { }

void
SelectionSource::addModel (SelectionScope scope, QItemSelectionModel * model)
{
  const auto parsed_scope_index = scope_index_of (scope);
  if (!parsed_scope_index.has_value ())
    {
      return;
    }
  if (model == nullptr)
    {
      z_warning (
        "A null selection model cannot join the '{}' scope",
        operations::to_string (scope));
      return;
    }
  const auto * source = model->model ();
  if (source == nullptr || !can_feed (scope, *source))
    {
      z_warning (
        "The model cannot feed the '{}' scope; it did not join the scope",
        operations::to_string (scope));
      return;
    }
  const auto scope_index = *parsed_scope_index;
  auto      &scope_models = models_[scope_index];
  if (std::ranges::contains (scope_models, model))
    {
      return;
    }
  scope_models.push_back (model);
  // the model leaves the scope when the view destroys it
  QObject::connect (model, &QObject::destroyed, this, [this, scope_index, model] {
    std::erase_if (models_[scope_index], [model] (const auto * candidate) {
      return candidate == model;
    });
  });
  // the scope keeps one selection
  QObject::connect (
    model, &QItemSelectionModel::selectionChanged, this,
    [this, scope_index, model] { keep_one_selection (scope_index, *model); });
  // a model that joins with a selection clears the other models
  keep_one_selection (scope_index, *model);
}

void
SelectionSource::keep_one_selection (
  std::size_t                scope_index,
  const QItemSelectionModel &model)
{
  const auto &scope_models = models_[scope_index];
  // a model acts on the selection of a scope while it is in the scope
  if (
    keeping_one_selection_ || !model.hasSelection ()
    || !std::ranges::contains (scope_models, &model))
    {
      return;
    }
  const QScopedValueRollback guard (keeping_one_selection_, true);
  for (auto * other : scope_models)
    {
      if (other != &model)
        {
          other->clearSelection ();
        }
    }
}

void
SelectionSource::removeModel (SelectionScope scope, QItemSelectionModel * model)
{
  const auto scope_index = scope_index_of (scope);
  if (!scope_index.has_value ())
    {
      return;
    }
  std::erase_if (models_[*scope_index], [model] (const auto * candidate) {
    return candidate == model;
  });
}

std::vector<ObjectRef>
SelectionSource::selected_items (SelectionScope scope) const
{
  std::vector<ObjectRef> items;
  // the models are indexed by the value of the scope
  z_return_val_if_fail (magic_enum::enum_contains (scope), {});
  for (const auto * selection_model : models_[static_cast<std::size_t> (scope)])
    {
      const auto indexes = selected_rows (*selection_model);
      switch (scope)
        {
        case SelectionScope::Timeline:
        case SelectionScope::MidiEditor:
        case SelectionScope::AutomationEditor:
        case SelectionScope::ChordEditor:
        case SelectionScope::AudioEditor:
          append_arranger_objects (*selection_model, indexes, items);
          break;
        case SelectionScope::Track:
          append_uuid_rows (
            indexes, structure::tracks::TrackCollection::TrackUuidStringRole,
            "track", items);
          break;
        case SelectionScope::Plugin:
          append_uuid_rows (
            indexes, plugins::PluginGroup::PluginUuidStringRole, "plugin",
            items);
          break;
        }
    }
  return items;
}

} // namespace zrythm::frontends::gui
