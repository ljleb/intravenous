#include <intravenous/graph/builder/event_retention_runtime.h>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace iv::graph_jit::detail {
namespace {
void insert_delayed_sequence(
    TimedEvent event,
    GlobalIndex origin,
    std::size_t loop_extra_latency,
    TimedEvent* target,
    std::size_t target_capacity,
    std::size_t& count) noexcept
{
    if (count >= target_capacity) return;
    event.time = event.time.advanced_by(loop_extra_latency);
    auto const order = RangeRelativeIndexOrder{origin};
    if (count == 0 || !order(event.time, target[count - 1].time)) {
        target[count++] = std::move(event);
        return;
    }
    auto const position = std::upper_bound(
        target,
        target + count,
        event.time,
        [&](GlobalIndex time, TimedEvent const& candidate) {
            return order(time, candidate.time);
        });
    std::move_backward(position, target + count, target + count + 1);
    *position = std::move(event);
    ++count;
}

void insert_delayed_ring(
    TimedEvent event,
    GlobalIndex origin,
    std::size_t loop_extra_latency,
    TimedEvent* target,
    std::size_t target_capacity,
    std::size_t read_index,
    std::size_t& write_index) noexcept
{
    if (write_index - read_index >= target_capacity) return;
    event.time = event.time.advanced_by(loop_extra_latency);
    auto const order = RangeRelativeIndexOrder{origin};
    auto const mask = target_capacity - 1;
    if (write_index == read_index
        || !order(event.time, target[(write_index - 1) & mask].time)) {
        target[write_index & mask] = std::move(event);
        ++write_index;
        return;
    }
    auto position = read_index;
    while (position != write_index
        && !order(event.time, target[position & mask].time)) {
        ++position;
    }
    for (auto i = write_index; i != position; --i) {
        target[i & mask] = std::move(target[(i - 1) & mask]);
    }
    target[position & mask] = std::move(event);
    ++write_index;
}
// The indices [first, last) of a sorted range [begin, end) whose events lie in
// [window_begin, window_begin + window_extent).
template<typename EventAt>
void select_final_window_indices(
    EventAt event_at,
    std::size_t& begin,
    std::size_t& end,
    GlobalIndex window_begin,
    std::size_t window_extent) noexcept
{
    auto const extent = static_cast<GlobalIndex::difference_type>(window_extent);
    auto last = end;
    while (last != begin
        && window_begin.signed_distance_to(event_at(last - 1).time) >= extent) {
        --last;
    }
    auto first = last;
    while (first != begin
        && window_begin.signed_distance_to(event_at(first - 1).time) >= 0) {
        --first;
    }
    begin = first;
    end = last;
}
} // namespace

extern "C" void iv_graph_jit_rebase_event_sequence(
    void* events,
    std::size_t event_count,
    GlobalIndex expected_position,
    GlobalIndex actual_position) noexcept
{
    if (events == nullptr || expected_position == actual_position) return;
    auto* sequence = static_cast<TimedEvent*>(events);
    auto const displacement = expected_position.forward_distance_to(
        actual_position);
    for (std::size_t index = 0; index < event_count; ++index) {
        sequence[index].time = sequence[index].time.advanced_by(displacement);
    }
}

extern "C" void iv_graph_jit_rebase_event_ring(
    void* events,
    std::size_t event_capacity,
    std::size_t read_index,
    std::size_t write_index,
    GlobalIndex expected_position,
    GlobalIndex actual_position) noexcept
{
    if (events == nullptr || event_capacity == 0
        || expected_position == actual_position) {
        return;
    }
    auto* ring = static_cast<TimedEvent*>(events);
    auto const displacement = expected_position.forward_distance_to(
        actual_position);
    for (auto cursor = read_index; cursor < write_index; ++cursor) {
        auto& event = ring[cursor & (event_capacity - 1)];
        event.time = event.time.advanced_by(displacement);
    }
}

extern "C" std::size_t iv_graph_jit_restore_event_carry(
    void const* carry_events,
    std::size_t carry_count,
    void* working_events,
    std::size_t working_capacity) noexcept
{
    if (carry_events == nullptr || working_events == nullptr) return 0;
    auto const bounded = std::min(carry_count, working_capacity);
    auto const* source = static_cast<TimedEvent const*>(carry_events);
    auto* target = static_cast<TimedEvent*>(working_events);
    std::copy_n(source, bounded, target);
    return bounded;
}

extern "C" std::size_t iv_graph_jit_commit_event_carry(
    void const* working_events,
    std::size_t working_count,
    GlobalIndex sample_index,
    std::size_t block_size,
    std::size_t retained_history_samples,
    std::size_t retained_latency_samples,
    void* carry_events,
    std::size_t carry_capacity) noexcept
{
    if (working_events == nullptr || carry_events == nullptr) return 0;

    auto const block_end = sample_index.advanced_by(block_size);
    auto const window = GlobalIndexRange{
        .begin = block_end.retreated_by(retained_history_samples),
        .extent = retained_history_samples + retained_latency_samples,
    };

    auto const* source = static_cast<TimedEvent const*>(working_events);
    auto* target = static_cast<TimedEvent*>(carry_events);
    std::size_t written = 0;
    for (std::size_t i = 0; i < working_count; ++i) {
        if (!window.contains(source[i].time)) continue;
        if (written == carry_capacity) break;
        target[written++] = source[i];
    }
    return written;
}

extern "C" std::size_t iv_graph_jit_restore_ordered_event_carry(
    void const* carry_events,
    std::size_t const* carry_source_indices,
    std::size_t carry_count,
    void* working_events,
    std::size_t* working_source_indices,
    std::size_t working_capacity) noexcept
{
    if (carry_events == nullptr || carry_source_indices == nullptr
        || working_events == nullptr || working_source_indices == nullptr) {
        return 0;
    }
    auto const bounded = std::min(carry_count, working_capacity);
    auto const* source = static_cast<TimedEvent const*>(carry_events);
    auto* target = static_cast<TimedEvent*>(working_events);
    std::copy_n(source, bounded, target);
    std::copy_n(carry_source_indices, bounded, working_source_indices);
    return bounded;
}

extern "C" std::size_t iv_graph_jit_commit_ordered_event_carry(
    void const* working_events,
    std::size_t const* working_source_indices,
    std::size_t working_count,
    GlobalIndex sample_index,
    std::size_t block_size,
    std::size_t retained_history_samples,
    std::size_t retained_latency_samples,
    void* carry_events,
    std::size_t* carry_source_indices,
    std::size_t carry_capacity) noexcept
{
    if (working_events == nullptr || working_source_indices == nullptr
        || carry_events == nullptr || carry_source_indices == nullptr) {
        return 0;
    }

    auto const block_end = sample_index.advanced_by(block_size);
    auto const window = GlobalIndexRange{
        .begin = block_end.retreated_by(retained_history_samples),
        .extent = retained_history_samples + retained_latency_samples,
    };

    auto const* source = static_cast<TimedEvent const*>(working_events);
    auto* target = static_cast<TimedEvent*>(carry_events);
    std::size_t written = 0;
    for (std::size_t i = 0; i < working_count; ++i) {
        if (!window.contains(source[i].time)) continue;
        if (written == carry_capacity) break;
        target[written] = source[i];
        carry_source_indices[written] = working_source_indices[i];
        ++written;
    }
    return written;
}

extern "C" std::size_t iv_graph_jit_prune_event_persistent_ring(
    void const* ring_events,
    std::size_t ring_capacity,
    std::size_t read_index,
    std::size_t write_index,
    GlobalIndex sample_index,
    std::size_t retained_history_samples) noexcept
{
    if (ring_events == nullptr || ring_capacity == 0) return write_index;

    auto const window_begin = sample_index.retreated_by(
        retained_history_samples);
    auto const* events = static_cast<TimedEvent const*>(ring_events);
    auto const mask = ring_capacity - 1;
    while (read_index != write_index) {
        auto const& event = events[read_index & mask];
        if (window_begin.signed_distance_to(event.time) >= 0) break;
        ++read_index;
    }
    return read_index;
}

extern "C" void iv_graph_jit_append_event_feedback(
    void const* source_events,
    std::size_t const* source_indices,
    std::size_t source_index_filter,
    std::uint32_t filter_source_index,
    std::size_t source_begin_index,
    std::size_t source_end_index,
    GlobalIndex sample_index,
    std::size_t loop_extra_latency,
    void* ring_events,
    std::size_t ring_capacity,
    std::size_t* ring_read_index,
    std::size_t* ring_write_index,
    std::uint32_t select_final_window,
    GlobalIndex window_begin,
    std::size_t window_extent) noexcept
{
    if (source_events == nullptr || ring_events == nullptr
        || (filter_source_index != 0 && source_indices == nullptr)
        || ring_capacity == 0 || ring_read_index == nullptr
        || ring_write_index == nullptr) {
        return;
    }

    auto* target = static_cast<TimedEvent*>(ring_events);
    auto const* source = static_cast<TimedEvent const*>(source_events);
    auto const mask = ring_capacity - 1;
    auto read_index = *ring_read_index;
    auto write_index = *ring_write_index;

    while (read_index != write_index) {
        auto const& event = target[read_index & mask];
        if (sample_index.signed_distance_to(event.time) >= 0) break;
        ++read_index;
    }

    source_begin_index = std::min(source_begin_index, source_end_index);
    if (select_final_window != 0) {
        select_final_window_indices(
            [&](std::size_t i) -> TimedEvent const& { return source[i]; },
            source_begin_index,
            source_end_index,
            window_begin,
            window_extent);
    }
    for (std::size_t i = source_begin_index; i < source_end_index; ++i) {
        if (filter_source_index != 0
            && source_indices[i] != source_index_filter) continue;
        insert_delayed_ring(
            source[i],
            sample_index,
            loop_extra_latency,
            target,
            ring_capacity,
            read_index,
            write_index);
    }
    *ring_read_index = read_index;
    *ring_write_index = write_index;
}

extern "C" void iv_graph_jit_append_event_feedback_sequence(
    void const* source_events,
    std::size_t const* source_indices,
    std::size_t source_index_filter,
    std::uint32_t filter_source_index,
    std::size_t source_begin_index,
    std::size_t source_end_index,
    GlobalIndex sample_index,
    std::size_t loop_extra_latency,
    void* target_events,
    std::size_t target_capacity,
    std::size_t* target_count,
    std::uint32_t select_final_window,
    GlobalIndex window_begin,
    std::size_t window_extent) noexcept
{
    if (source_events == nullptr || target_events == nullptr
        || (filter_source_index != 0 && source_indices == nullptr)
        || target_count == nullptr || target_capacity == 0) {
        return;
    }

    auto const* source = static_cast<TimedEvent const*>(source_events);
    auto* target = static_cast<TimedEvent*>(target_events);
    auto count = std::min(*target_count, target_capacity);
    source_begin_index = std::min(source_begin_index, source_end_index);
    if (select_final_window != 0) {
        select_final_window_indices(
            [&](std::size_t i) -> TimedEvent const& { return source[i]; },
            source_begin_index,
            source_end_index,
            window_begin,
            window_extent);
    }
    for (std::size_t i = source_begin_index;
         i < source_end_index; ++i) {
        if (filter_source_index != 0
            && source_indices[i] != source_index_filter) continue;
        insert_delayed_sequence(
            source[i],
            sample_index,
            loop_extra_latency,
            target,
            target_capacity,
            count);
    }
    *target_count = count;
}

extern "C" void iv_graph_jit_append_event_feedback_sequence_ring_source(
    void const* source_events,
    std::size_t const* source_indices,
    std::size_t source_index_filter,
    std::uint32_t filter_source_index,
    std::size_t source_capacity,
    std::size_t source_begin_index,
    std::size_t source_end_index,
    GlobalIndex sample_index,
    std::size_t loop_extra_latency,
    void* target_events,
    std::size_t target_capacity,
    std::size_t* target_count,
    std::uint32_t select_final_window,
    GlobalIndex window_begin,
    std::size_t window_extent) noexcept
{
    if (source_events == nullptr || source_capacity == 0
        || (filter_source_index != 0 && source_indices == nullptr)
        || target_events == nullptr || target_count == nullptr
        || target_capacity == 0) {
        return;
    }

    auto const* source = static_cast<TimedEvent const*>(source_events);
    auto* target = static_cast<TimedEvent*>(target_events);
    auto const source_mask = source_capacity - 1;
    auto count = std::min(*target_count, target_capacity);
    source_begin_index = std::min(source_begin_index, source_end_index);
    if (select_final_window != 0) {
        select_final_window_indices(
            [&](std::size_t i) -> TimedEvent const& { return source[i & source_mask]; },
            source_begin_index,
            source_end_index,
            window_begin,
            window_extent);
    }
    for (std::size_t i = source_begin_index;
         i < source_end_index; ++i) {
        if (filter_source_index != 0
            && source_indices[i & source_mask] != source_index_filter) continue;
        insert_delayed_sequence(
            source[i & source_mask],
            sample_index,
            loop_extra_latency,
            target,
            target_capacity,
            count);
    }
    *target_count = count;
}

extern "C" void iv_graph_jit_append_event_feedback_ring_source(
    void const* source_events,
    std::size_t const* source_indices,
    std::size_t source_index_filter,
    std::uint32_t filter_source_index,
    std::size_t source_capacity,
    std::size_t source_begin_index,
    std::size_t source_end_index,
    GlobalIndex sample_index,
    std::size_t loop_extra_latency,
    void* ring_events,
    std::size_t ring_capacity,
    std::size_t* ring_read_index,
    std::size_t* ring_write_index,
    std::uint32_t select_final_window,
    GlobalIndex window_begin,
    std::size_t window_extent) noexcept
{
    if (source_events == nullptr || source_capacity == 0
        || (filter_source_index != 0 && source_indices == nullptr)
        || ring_events == nullptr || ring_capacity == 0
        || ring_read_index == nullptr || ring_write_index == nullptr) {
        return;
    }

    auto* target = static_cast<TimedEvent*>(ring_events);
    auto const* source = static_cast<TimedEvent const*>(source_events);
    auto const source_mask = source_capacity - 1;
    auto const target_mask = ring_capacity - 1;
    auto read_index = *ring_read_index;
    auto write_index = *ring_write_index;

    while (read_index != write_index) {
        auto const& event = target[read_index & target_mask];
        if (sample_index.signed_distance_to(event.time) >= 0) break;
        ++read_index;
    }

    source_begin_index = std::min(source_begin_index, source_end_index);
    if (select_final_window != 0) {
        select_final_window_indices(
            [&](std::size_t i) -> TimedEvent const& { return source[i & source_mask]; },
            source_begin_index,
            source_end_index,
            window_begin,
            window_extent);
    }
    for (std::size_t i = source_begin_index; i < source_end_index; ++i) {
        if (filter_source_index != 0
            && source_indices[i & source_mask] != source_index_filter) continue;
        insert_delayed_ring(
            source[i & source_mask],
            sample_index,
            loop_extra_latency,
            target,
            ring_capacity,
            read_index,
            write_index);
    }
    *ring_read_index = read_index;
    *ring_write_index = write_index;
}

} // namespace iv::graph_jit::detail
