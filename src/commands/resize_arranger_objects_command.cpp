// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "commands/resize_arranger_objects_command.h"
#include "dsp/content_time_warp.h"
#include "dsp/position.h"
#include "dsp/tick_types.h"
#include "utils/math_utils.h"

namespace zrythm::commands
{
ResizeArrangerObjectsCommand::ResizeArrangerObjectsCommand (
  std::vector<structure::arrangement::ArrangerObjectUuidReference> objects,
  ResizeType                                                       type,
  ResizeDirection                                                  direction,
  double                                                           delta)
    : Command (QObject::tr ("Resize Objects"), EngineRequirement::None),
      objects_ (std::move (objects)), type_ (type), direction_ (direction),
      delta_ (delta)
{
  // Store original state for undo
  original_states_.reserve (objects_.size ());

  for (const auto &obj_ref : objects_)
    {
      OriginalState state;
      std::visit (
        [&] (auto &&obj) {
          using ObjectT = utils::base_type<decltype (obj)>;

          // Always store position
          state.position = units::ticks (obj->position ()->ticks ());

          // Store length if this object type has Bounds
          if constexpr (structure::arrangement::BoundedObject<ObjectT>)
            {
              state.length = units::ticks (obj->length ()->ticks ());
            }

          // Store loop points if this is a Clip
          if constexpr (structure::arrangement::ClipObject<ObjectT>)
            {
              state.clipStart =
                units::ticks (obj->clipStartPosition ()->ticks ());
              state.loopStart =
                units::ticks (obj->loopStartPosition ()->ticks ());
              state.loopEnd = units::ticks (obj->loopEndPosition ()->ticks ());
              state.boundsTracked = obj->trackBounds ();
            }

          // Store the fade lengths if this is an AudioClip
          if constexpr (structure::arrangement::FadeableObject<ObjectT>)
            {
              state.fadeInLength =
                units::ticks (obj->fadeRange ()->fadeInLength ()->ticks ());
              state.fadeOutLength =
                units::ticks (obj->fadeRange ()->fadeOutLength ()->ticks ());
            }

          if constexpr (structure::arrangement::ClipObject<ObjectT>)
            {
              const auto first = obj->first_child_position ();
              if (first.has_value ())
                state.firstChildTicks = first->asQuantity ();
            }
        },
        convert_to_variant_qobj<
          structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ()));

      original_states_.push_back (state);
    }
}

void
ResizeArrangerObjectsCommand::undo ()
{
  for (size_t i = 0; i < objects_.size () && i < original_states_.size (); ++i)
    {
      const auto &obj_ref = objects_[i];
      const auto &original_state = original_states_[i];

      std::visit (
        [&] (auto &&obj) {
          using ObjectT = utils::base_type<decltype (obj)>;

          // Restore position
          obj->position ()->setTicks (original_state.position.in (units::ticks));

          // Restore loop points if this is a Clip
          if constexpr (structure::arrangement::ClipObject<ObjectT>)
            {
              obj->setTrackBounds (original_state.boundsTracked);
              obj->clipStartPosition ()->setTicks (
                original_state.clipStart.in (units::ticks));
              obj->loopStartPosition ()->setTicks (
                original_state.loopStart.in (units::ticks));
              obj->loopEndPosition ()->setTicks (
                original_state.loopEnd.in (units::ticks));
            }

          // Restore length if this object type has Bounds
          if constexpr (structure::arrangement::BoundedObject<ObjectT>)
            {
              if (original_state.length.in (units::ticks) > 0)
                {
                  obj->length ()->setTicks (
                    original_state.length.in (units::ticks));
                }
            }

          // Restore the fade lengths if this is an AudioClip
          if constexpr (structure::arrangement::FadeableObject<ObjectT>)
            {
              obj->fadeRange ()->fadeInLength ()->setTicks (
                original_state.fadeInLength.in (units::ticks));
              obj->fadeRange ()->fadeOutLength ()->setTicks (
                original_state.fadeOutLength.in (units::ticks));
            }

          // Restore children positions
          if constexpr (structure::arrangement::ClipObject<ObjectT>)
            {
              if (original_state.firstChildTicks.has_value ())
                {
                  const auto first = obj->first_child_position ();
                  if (first.has_value ())
                    {
                      const auto child_delta =
                        *original_state.firstChildTicks - first->asQuantity ();
                      obj->shift_all_children (dsp::ContentTick{ child_delta });
                    }
                }
            }
        },
        convert_to_variant_qobj<
          structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ()));
    }
}

dsp::ContentTick
ResizeArrangerObjectsCommand::content_delta_for (
  const structure::arrangement::Clip &clip,
  ResizeDirection                     direction,
  dsp::TimelineTick                   timeline_delta)
{
  const auto *           warp = clip.contentWarp ();
  const auto             clip_start = clip.position ()->asTick ();
  const dsp::ContentTick old_content_len = clip.length ()->asTick ();

  if (direction == ResizeDirection::FromEnd)
    {
      const dsp::TimelineTick old_tl_end =
        warp->contentToTimeline (old_content_len);
      const dsp::ContentTick new_content_len =
        warp->timelineToContent (old_tl_end + timeline_delta);
      return new_content_len - old_content_len;
    }
  return warp->timelineToContent (clip_start + timeline_delta)
         - warp->timelineToContent (clip_start);
}

void
ResizeArrangerObjectsCommand::redo ()
{
  for (size_t i = 0; i < objects_.size () && i < original_states_.size (); ++i)
    {
      const auto &obj_ref = objects_[i];
      const auto &original_state = original_states_[i];

      std::visit (
        [&] (auto &&obj) {
          using ObjectT = utils::base_type<decltype (obj)>;

          // delta_ is a number of timeline ticks, as is the position.
          // Length and loop positions are content ticks. The delta of the
          // bounds or of the loop points of a clip goes through the warp
          // map of the clip, so that it stays accurate when the tempo
          // varies across the clip. A fade is a length in ticks and takes
          // delta_ as it is.
          const dsp::TimelineTick tl_delta{ units::ticks (delta_) };
          const auto              content_delta_val = [&] {
            if constexpr (structure::arrangement::ClipObject<ObjectT>)
              {
                if (type_ != ResizeType::Fades)
                  {
                    return content_delta_for (*obj, direction_, tl_delta)
                      .asDouble ();
                  }
              }
            return delta_;
          }();

          switch (type_)
            {
            case ResizeType::Bounds:
              {
                if constexpr (structure::arrangement::BoundedObject<ObjectT>)
                  {
                    // If normal-resizing and not already looped, force track
                    // bounds
                    if constexpr (structure::arrangement::ClipObject<ObjectT>)
                      {
                        if (!obj->looped ())
                          {
                            obj->setTrackBounds (true);
                          }
                      }

                    if (direction_ == ResizeDirection::FromStart)
                      {
                        // Adjust position and length to maintain end position
                        const double new_position =
                          original_state.position.in (units::ticks) + delta_;
                        const double new_length = std::max (
                          original_state.length.in (units::ticks)
                            - content_delta_val,
                          1.0);
                        obj->position ()->setTicks (new_position);
                        obj->length ()->setTicks (new_length);

                        // Adjust children positions accordingly
                        if constexpr (
                          structure::arrangement::ClipObject<ObjectT>)
                          {
                            obj->shift_all_children (
                              dsp::ContentTick{
                                units::ticks (-content_delta_val) });
                          }
                      }
                    else // FromEnd
                      {
                        // Adjust length
                        const double new_length = std::max (
                          original_state.length.in (units::ticks)
                            + content_delta_val,
                          1.0);
                        obj->length ()->setTicks (new_length);
                      }

                    // Automatically re-track bounds
                    if constexpr (structure::arrangement::ClipObject<ObjectT>)
                      {
                        if (!obj->looped ())
                          {
                            obj->setTrackBounds (true);
                          }
                      }
                  }
                break;
              }
            case ResizeType::LoopPoints:
              {
                if constexpr (structure::arrangement::ClipObject<ObjectT>)
                  {
                    // If loop-resizing, don't track bounds
                    obj->setTrackBounds (false);

                    if (direction_ == ResizeDirection::FromStart)
                      {
                        // Adjust position and length to maintain end position
                        const double new_position =
                          original_state.position.in (units::ticks) + delta_;
                        const double new_length = std::max (
                          original_state.length.in (units::ticks)
                            - content_delta_val,
                          1.0);
                        obj->position ()->setTicks (new_position);
                        obj->length ()->setTicks (new_length);

                        const auto loop_len =
                          obj->get_loop_length_in_ticks ().asDouble ();

                        // We only need to adjust Clip Start
                        auto new_clip_start_pos =
                          obj->clipStartPosition ()->ticks ();
                        new_clip_start_pos += content_delta_val;

                        // make sure clip start goes back to loop start
                        // if it exceeds loop end
                        while (
                          new_clip_start_pos
                          >= obj->loopEndPosition ()->ticks ())
                          {
                            new_clip_start_pos -= loop_len;
                          }

                        // If original clip start position was within the loop
                        // and now we're before the loop start, just keep
                        // looping backwards
                        if (
                          obj->clipStartPosition ()->ticks ()
                            >= obj->loopStartPosition ()->ticks ()
                          && new_clip_start_pos
                               < obj->loopStartPosition ()->ticks ())
                          {
                            while (
                              new_clip_start_pos
                              < obj->loopStartPosition ()->ticks ())
                              {
                                new_clip_start_pos += loop_len;
                              }
                          }
                        // Otherwise special case (clip start was already before
                        // the looped part): expand the clip backwards while
                        // keeping the rest of the contents in place
                        else if (new_clip_start_pos < 0.0)
                          {
                            if constexpr (
                              structure::arrangement::ClipObject<ObjectT>)
                              {
                                obj->shift_all_children (
                                  dsp::ContentTick{
                                    units::ticks (-new_clip_start_pos) });
                              }

                            obj->loopStartPosition ()->addTicks (
                              -new_clip_start_pos);
                            obj->loopEndPosition ()->addTicks (
                              -new_clip_start_pos);
                            new_clip_start_pos = 0.f;
                          }

                        obj->clipStartPosition ()->setTicks (new_clip_start_pos);
                      }
                    else // FromEnd
                      {
                        // Adjust length
                        const double new_length = std::max (
                          original_state.length.in (units::ticks)
                            + content_delta_val,
                          1.0);
                        obj->length ()->setTicks (new_length);
                      }
                  }
                break;
              }
            case ResizeType::Fades:
              {
                if constexpr (structure::arrangement::FadeableObject<ObjectT>)
                  {
                    if (direction_ == ResizeDirection::FromStart)
                      {
                        // Adjust the fade-in length
                        const double new_fade_in = std::max (
                          original_state.fadeInLength.in (units::ticks) + delta_,
                          0.0);
                        obj->fadeRange ()->fadeInLength ()->setTicks (
                          new_fade_in);
                      }
                    else // FromEnd
                      {
                        // Adjust the fade-out length
                        const double new_fade_out = std::max (
                          original_state.fadeOutLength.in (units::ticks) + delta_,
                          0.0);
                        obj->fadeRange ()->fadeOutLength ()->setTicks (
                          new_fade_out);
                      }
                  }
                break;
              }
            }
        },
        convert_to_variant_qobj<
          structure::arrangement::ArrangerObjectPtrVariant> (obj_ref.get ()));
    }
  last_redo_timestamp_ = std::chrono::steady_clock::now ();
}
}
