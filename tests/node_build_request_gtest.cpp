#include <intravenous/basic_nodes/filters.h>
#include <intravenous/port_names.h>
#include <intravenous/basic_nodes/automation.h>
#include <intravenous/basic_nodes/beats.h>
#include <intravenous/basic_nodes/click_detector.h>
#include <intravenous/basic_nodes/resampling.h>
#include <intravenous/basic_nodes/sampler.h>
#include <intravenous/basic_nodes/shaping.h>
#include <intravenous/graph/reflected_node_description.h>
#include <intravenous/node/coverage_port_context.h>
#include <intravenous/node/tick.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace {

TEST(PortNames, RequiresAnIdentifierAndAllowsOptionalDisplayNames)
{
    EXPECT_THROW((iv::PortNames{"", "Signal"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"phase_offset", "", "Phase offset"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"Phase", "Phase"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"phase__offset", "Phase offset"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"out_", "Out"}), std::logic_error);
    EXPECT_NO_THROW((iv::PortNames{"out_2", "Out 2", "Signal output 2"}));
    EXPECT_TRUE(iv::PortNames::generated().identifier.empty());
}

TEST(PortNames, LeafOverloadsKeepShortAndLongNamesWithTypedOptions)
{
    auto const identifier = iv::input<iv::Sample>("signal");
    EXPECT_EQ(identifier.name, "signal");
    EXPECT_TRUE(identifier.display_name.empty());
    EXPECT_TRUE(identifier.short_display_name.empty());

    auto const short_only = iv::input<iv::Sample>("signal", "Sig", iv::InputAccess::sequential, {.min = -1});
    EXPECT_EQ(short_only.display_name, "Sig");
    EXPECT_TRUE(short_only.short_display_name.empty());
    EXPECT_EQ(std::get<0>(short_only.options).min, iv::Sample{-1});

    auto const both = iv::output<iv::Sample>(
        "signal", "Sig", "Signal output", iv::OutputProduction::sequential, iv::OutputRealization::buffered);
    EXPECT_EQ(both.name, "signal");
    EXPECT_EQ(both.display_name, "Signal output");
    EXPECT_EQ(both.short_display_name, "Sig");
    EXPECT_EQ(both.realization, iv::OutputRealization::buffered);
}

TEST(PortNames, DistinguishesSeparatorsFromPunctuationInUnicodeLabels)
{
    EXPECT_NO_THROW((iv::PortNames{"signal", "周波数 ·N·m", "Hz→MIDI"}));
    EXPECT_NO_THROW((iv::PortNames{"signal", "A|B", "| Wet"}));
    EXPECT_THROW((iv::PortNames{"signal", "A | B"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"signal", "Signal", "A\u00a0| B"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"signal", "N · m"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"signal", "Hz → MIDI"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"signal", "Line\nBreak"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"signal", " Padded", "Short"}), std::logic_error);
    EXPECT_THROW((iv::PortNames{"signal", "\xff"}), std::logic_error);
    EXPECT_EQ(iv::details::port_display_name_error("A → B"), "contains reserved separator ' → '");
}

iv::GlobalIndex index(std::int64_t value)
{
    return iv::GlobalIndex::from_signed(value);
}

TEST(ClickDetector, DetectsAOneChannelStepInAContinuousTone)
{
    iv::ClickDetector::State detector;
    std::vector<std::size_t> clicks;
    for (std::size_t frame = 0; frame < 512; ++frame) {
        auto const tone = 0.25f * std::sin(static_cast<float>(frame) / 32);
        auto const right = frame >= 256 ? tone + 0.2f : tone;
        if (detector.detect(tone, right, iv::ClickDetector::default_threshold)) clicks.push_back(frame);
    }
    EXPECT_EQ(clicks, (std::vector<std::size_t>{256}));
}

iv::GlobalIndexRange range(std::int64_t begin, std::int64_t end)
{
    return iv::GlobalIndexRange::from_begin_and_end(index(begin), index(end));
}

iv::IndexCoverage index_coverage(
    std::initializer_list<std::pair<std::int64_t, std::int64_t>> ranges)
{
    iv::IndexCoverage result;
    for (auto const [begin, end] : ranges) result.include(range(begin, end));
    return result;
}

iv::ReflectedContinuousPortStorageBinding sample_storage_binding(
    std::span<iv::Sample> samples,
    iv::ChannelLayout layout = iv::mono_planar_channel_layout)
{
    auto geometry = iv::continuous_value_storage_geometry(
        iv::ContinuousValueTypeId::sample, std::nullopt);
    IV_ASSERT(geometry.has_value(),
        "Sample must have a registered continuous storage geometry");
    iv::ReflectedContinuousPortStorageBinding result{
        .geometry = *geometry,
        .value_capacity = samples.size(),
        .channel_layout = layout,
    };
    result.channels[0] = {
        .storage = reinterpret_cast<std::byte*>(samples.data()),
        .value_capacity = samples.size(),
        .value_stride_bytes = sizeof(iv::Sample),
    };
    return result;
}

iv::ReflectedContinuousPortStorageBinding stereo_sample_storage_binding(std::span<iv::Sample> samples)
{
    auto binding = sample_storage_binding(samples.first(samples.size() / 2),
        {iv::ChannelTypeId::stereo, iv::SampleStreamLayout::interleaved});
    binding.channels[0].value_stride_bytes = 2 * sizeof(iv::Sample);
    binding.channels[1] = binding.channels[0];
    binding.channels[1].storage += sizeof(iv::Sample);
    return binding;
}

iv::ReflectedContinuousInputPortBinding sample_input_binding(
    std::span<iv::Sample> samples)
{
    return {
        .storage = sample_storage_binding(samples),
        .contiguous_value_capacity = samples.size(),
    };
}

iv::ReflectedContinuousOutputPortBinding sample_output_binding(
    std::span<iv::Sample> samples,
    iv::ChannelLayout layout = iv::mono_planar_channel_layout)
{
    return {
        .storage = sample_storage_binding(samples, layout),
    };
}

TEST(TickOutputPort, LatencyAllowsRevisionAndHistoryAllowsReading)
{
    std::array<iv::Sample, 8> samples{};
    auto binding = sample_output_binding(samples);
    binding.latency = 2;
    auto const begin = iv::FractionalGlobalIndex::from_global(index(4));
    iv::details::ContinuousOutputPort<iv::Sample> write_only{binding, begin, 4, 4, 2};
    static_assert(!std::is_convertible_v<decltype(write_only.value(0)), iv::Sample>);
    static_assert(!std::is_convertible_v<decltype(write_only.block()[0]), iv::Sample>);
    static_assert(!std::is_convertible_v<decltype(write_only.update_value()), iv::Sample>);
    write_only.update(iv::Sample{3}, 1);
    write_only.block()[0] = iv::Sample{5};
    EXPECT_FLOAT_EQ(samples[2].value, 3.f);
    EXPECT_FLOAT_EQ(samples[4].value, 5.f);
#if GTEST_HAS_DEATH_TEST
    EXPECT_DEATH(static_cast<void>(write_only.get(1)), "outside its declared history");
    write_only.push(iv::Sample{6});
    EXPECT_DEATH(static_cast<void>(write_only.get()), "outside its declared history");
#endif

    binding.history = 2;
    iv::details::ContinuousOutputPort<iv::Sample> readable{binding, begin, 4, 4, 2};
    EXPECT_FLOAT_EQ(readable.get(1).value, 3.f);
#if GTEST_HAS_DEATH_TEST
    EXPECT_DEATH(static_cast<void>(readable.get(2)), "outside its declared history");
#endif
}

struct BatchOnlyTickNode {
    int id = 0;
    static inline std::vector<int>* calls = nullptr;

    static constexpr auto inputs() { return std::tuple{}; }
    static constexpr auto outputs() { return std::tuple{}; }

    static void tick_block_batch(
        iv::TickBlockBatchContext<BatchOnlyTickNode> const& context)
    {
        for (auto lane : context) calls->push_back(lane.node().id);
    }
};

struct PointwiseBatchNode {
    int id = 0;
    static inline std::vector<std::pair<std::uint64_t, int>>* calls = nullptr;

    static constexpr auto inputs() { return std::tuple{}; }
    static constexpr auto outputs() { return std::tuple{}; }

    void tick(iv::TickSampleContext<PointwiseBatchNode> const& context) const
    {
        calls->emplace_back(context.value_index, id);
    }
};

struct ReflectedBatchOutputNode {
    iv::Sample value = 0.0f;

    static constexpr auto inputs() { return std::tuple{}; }
    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>(
            {"output", "Output"}, iv::OutputProduction::sequential)};
    }

    static void tick_block_batch(
        iv::TickBlockBatchContext<ReflectedBatchOutputNode> const& context)
    {
        for (auto lane : context) {
            auto output = lane.template output<"output">().block();
            for (auto sample : output) sample = lane.node().value;
        }
    }

    static void skip_block_batch(
        iv::SkipBlockBatchContext<ReflectedBatchOutputNode> const& context)
    {
        for (auto lane : context) {
            auto output = lane.template output<"output">().block();
            for (auto sample : output) sample = -lane.node().value;
        }
    }
};

TEST(TickBatchContext, BatchOnlyCallbackHasScalarAndRangeAdapters)
{
    BatchOnlyTickNode first{.id = 1};
    BatchOnlyTickNode second{.id = 2};
    iv::TickBlockContext<BatchOnlyTickNode> first_context{
        iv::TickContext<BatchOnlyTickNode>{},
        iv::FractionalGlobalIndex::from_global(index(0)), 8};
    iv::TickBlockContext<BatchOnlyTickNode> second_context{
        iv::TickContext<BatchOnlyTickNode>{},
        iv::FractionalGlobalIndex::from_global(index(0)), 8};
    std::array bindings{
        iv::details::TickBatchLaneBinding<
            BatchOnlyTickNode,
            iv::TickBlockContext<BatchOnlyTickNode>>{
                .node = &first, .context = &first_context},
        iv::details::TickBatchLaneBinding<
            BatchOnlyTickNode,
            iv::TickBlockContext<BatchOnlyTickNode>>{
                .node = &second, .context = &second_context},
    };
    std::vector<int> calls;
    BatchOnlyTickNode::calls = &calls;

    iv::do_tick_block(first, first_context);
    iv::TickBlockBatchContext<BatchOnlyTickNode> batch{bindings};
    EXPECT_EQ(batch.size(), 2u);
    EXPECT_FALSE(batch.empty());
    EXPECT_EQ(batch[1].node().id, 2);
    iv::do_tick_block_batch(batch);

    EXPECT_EQ(calls, (std::vector<int>{1, 1, 2}));
}

TEST(TickBatchContext, PointwiseAdapterRunsSampleMajorThenLaneMinor)
{
    PointwiseBatchNode first{.id = 1};
    PointwiseBatchNode second{.id = 2};
    iv::TickBlockContext<PointwiseBatchNode> first_context{
        iv::TickContext<PointwiseBatchNode>{},
        iv::FractionalGlobalIndex::from_global(index(0)), 3};
    iv::TickBlockContext<PointwiseBatchNode> second_context{
        iv::TickContext<PointwiseBatchNode>{},
        iv::FractionalGlobalIndex::from_global(index(0)), 3};
    std::array bindings{
        iv::details::TickBatchLaneBinding<
            PointwiseBatchNode,
            iv::TickBlockContext<PointwiseBatchNode>>{
                .node = &first, .context = &first_context},
        iv::details::TickBatchLaneBinding<
            PointwiseBatchNode,
            iv::TickBlockContext<PointwiseBatchNode>>{
                .node = &second, .context = &second_context},
    };
    std::vector<std::pair<std::uint64_t, int>> calls;
    PointwiseBatchNode::calls = &calls;
    iv::TickBlockBatchContext<PointwiseBatchNode> batch{bindings};

    iv::do_tick_block_batch(batch);

    EXPECT_EQ(calls, (std::vector<std::pair<std::uint64_t, int>>{
        {0, 1}, {0, 2}, {1, 1}, {1, 2}, {2, 1}, {2, 2}}));
}

TEST(TickBatchContext, ReflectedBatchAnchorsKeepLanePortBindingsSeparate)
{
    ReflectedBatchOutputNode first{.value = 1.25f};
    ReflectedBatchOutputNode second{.value = -3.5f};
    std::array<iv::Sample, 8> first_storage{};
    std::array<iv::Sample, 8> second_storage{};
    std::array first_outputs{
        sample_output_binding(std::span{first_storage})};
    std::array second_outputs{
        sample_output_binding(std::span{second_storage})};
    first_outputs[0].sequential_begin_index = 2;
    second_outputs[0].sequential_begin_index = 3;
    std::array lanes{
        iv::ReflectedNodeTickBatchLane{
            .node_data = &first,
            .context = iv::ReflectedNodeTickContext{
                .continuous_output_bindings = first_outputs,
            },
            .index = index(40),
            .block_size = 4,
        },
        iv::ReflectedNodeTickBatchLane{
            .node_data = &second,
            .context = iv::ReflectedNodeTickContext{
                .continuous_output_bindings = second_outputs,
            },
            .index = index(40),
            .block_size = 4,
        },
    };
    auto const operations =
        iv::details::node_compiler_operations<ReflectedBatchOutputNode>();

    operations.tick_block_batch(
        iv::ReflectedNodeTickBatchContext{.lanes = lanes});

    EXPECT_EQ(first_storage, (std::array<iv::Sample, 8>{
        0.0f, 0.0f, 1.25f, 1.25f, 1.25f, 1.25f, 0.0f, 0.0f}));
    EXPECT_EQ(second_storage, (std::array<iv::Sample, 8>{
        0.0f, 0.0f, 0.0f, -3.5f, -3.5f, -3.5f, -3.5f, 0.0f}));

    operations.skip_block_batch(
        iv::ReflectedNodeTickBatchContext{.lanes = lanes});

    EXPECT_EQ(first_storage, (std::array<iv::Sample, 8>{
        0.0f, 0.0f, -1.25f, -1.25f, -1.25f, -1.25f, 0.0f, 0.0f}));
    EXPECT_EQ(second_storage, (std::array<iv::Sample, 8>{
        0.0f, 0.0f, 0.0f, 3.5f, 3.5f, 3.5f, 3.5f, 0.0f}));
}

struct PointwisePhysicalOriginNode {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::Sample>({"input", "Input"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::array{
            iv::output<iv::Sample>({"output", "Output"}, iv::OutputProduction::sequential)};
    }

    void tick(iv::TickSampleContext<PointwisePhysicalOriginNode> const& ctx) const
    {
        ctx.output<"output">().push(ctx.input<"input">().get());
    }
};

template<class Access>
concept HasBlock = requires(Access const& access) { access.block(); };

template<class Access>
concept HasBlockExtended = requires(Access const& access) {
    access.block_extended();
};

template<class Access>
concept HasBlockSize = requires(Access const& access) {
    access.block_size();
};

template<class Access>
concept HasCurrentBlockIndex = requires(Access const& access) {
    access[std::size_t{}];
};

template<class Access>
concept HasInputValueOffset = requires(Access const& access) {
    access.get_value(std::size_t{}, std::size_t{});
};

template<class Access>
concept HasOutputValueOffset = requires(Access const& access) {
    access.value(std::size_t{}, std::size_t{});
};

template<class Access>
concept HasCurrentOutput = requires(Access const& access) {
    access();
};

template<class Access>
concept HasDynamicChannelCurrentOutput = requires(Access const& access) {
    access(std::size_t{});
};

using PointSampleInput = decltype(
    std::declval<iv::TickSampleContext<PointwisePhysicalOriginNode> const&>()
        .template input<0>());
using BlockSampleInput = decltype(
    std::declval<iv::TickBlockContext<PointwisePhysicalOriginNode> const&>()
        .template input<0>());
using PointSampleOutput = decltype(
    std::declval<iv::TickSampleContext<PointwisePhysicalOriginNode> const&>()
        .template output<0>());
using BlockSampleOutput = decltype(
    std::declval<iv::TickBlockContext<PointwisePhysicalOriginNode> const&>()
        .template output<0>());

static_assert(!HasBlock<PointSampleInput>);
static_assert(HasBlockExtended<PointSampleInput>);
static_assert(!HasBlockSize<PointSampleInput>);
static_assert(!HasCurrentBlockIndex<PointSampleInput>);
static_assert(!HasInputValueOffset<PointSampleInput>);
static_assert(HasBlock<BlockSampleInput>);
static_assert(HasBlockExtended<BlockSampleInput>);
static_assert(HasBlockSize<BlockSampleInput>);
static_assert(HasCurrentBlockIndex<BlockSampleInput>);
static_assert(HasInputValueOffset<BlockSampleInput>);

static_assert(!HasBlock<PointSampleOutput>);
static_assert(!HasBlockSize<PointSampleOutput>);
static_assert(!HasCurrentBlockIndex<PointSampleOutput>);
static_assert(!HasOutputValueOffset<PointSampleOutput>);
static_assert(HasCurrentOutput<PointSampleOutput>);
static_assert(HasDynamicChannelCurrentOutput<PointSampleOutput>);
static_assert(HasBlock<BlockSampleOutput>);
static_assert(HasBlockSize<BlockSampleOutput>);
static_assert(HasCurrentBlockIndex<BlockSampleOutput>);
static_assert(HasOutputValueOffset<BlockSampleOutput>);
static_assert(HasCurrentOutput<BlockSampleOutput>);
static_assert(HasDynamicChannelCurrentOutput<BlockSampleOutput>);

struct PointwiseExtendedHistoryNode {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::Sample>({"input", "Input"}, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::array{
            iv::output<iv::Sample>({"output", "Output"}, iv::OutputProduction::sequential)};
    }

    void constrain_ports(
        iv::ConstrainPortsContext<PointwiseExtendedHistoryNode>& ctx) const
    {
        ctx.input<"input">().history() = 2;
    }

    void tick(
        iv::TickSampleContext<PointwiseExtendedHistoryNode> const& ctx) const
    {
        auto const extended = ctx.input<"input">().block_extended();
        iv::Sample total = 0.0f;
        for (auto const value : extended) total += value;
        ctx.output<"output">().push(total);
    }
};

TEST(TickPointwiseExecution, AppliesValueOffsetToEachPortPhysicalOrigin)
{
    std::array<iv::Sample, 16> input_storage{};
    std::array<iv::Sample, 16> output_storage{};
    input_storage[5] = 10.0f;
    input_storage[6] = 11.0f;
    input_storage[7] = 12.0f;
    input_storage[8] = 13.0f;

    std::array inputs{sample_input_binding(std::span{input_storage})};
    std::array outputs{sample_output_binding(std::span{output_storage})};
    inputs[0].sequential_begin_index = 5;
    outputs[0].sequential_begin_index = 13;

    iv::do_tick_block(
        PointwisePhysicalOriginNode{},
        iv::TickBlockContext<PointwisePhysicalOriginNode>{
            iv::TickContext<PointwisePhysicalOriginNode>{
                iv::details::TickPortBindings<PointwisePhysicalOriginNode>{
                    .continuous_inputs = inputs,
                    .continuous_outputs = outputs,
                },
            },
            iv::FractionalGlobalIndex::from_global(index(1000)),
            4,
        });

    EXPECT_FLOAT_EQ(output_storage[13], 10.0f);
    EXPECT_FLOAT_EQ(output_storage[14], 11.0f);
    EXPECT_FLOAT_EQ(output_storage[15], 12.0f);
    EXPECT_FLOAT_EQ(output_storage[0], 13.0f);
    EXPECT_FLOAT_EQ(output_storage[5], 0.0f);
}

TEST(TickPointwiseExecution, ExposesHistoryPlusOneCurrentValue)
{
    std::array<iv::Sample, 8> input_storage{
        0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
    std::array<iv::Sample, 8> output_storage{};
    std::array<iv::Sample, 4> contiguous_scratch{};

    std::array inputs{sample_input_binding(std::span{input_storage})};
    std::array outputs{sample_output_binding(std::span{output_storage})};
    inputs[0].history = 2;
    inputs[0].sequential_begin_index = 7;
    inputs[0].contiguous_value_capacity = contiguous_scratch.size();
    inputs[0].storage.channels[0].contiguous_scratch =
        reinterpret_cast<std::byte*>(contiguous_scratch.data());

    auto const context = iv::ReflectedNodeTickContext{
        .continuous_input_bindings = inputs,
        .continuous_output_bindings = outputs,
    };
    auto const operations =
        iv::details::node_compiler_operations<PointwiseExtendedHistoryNode>();
    PointwiseExtendedHistoryNode node;
    operations.tick_block(
        &node, context, index(100), 2);

    EXPECT_FLOAT_EQ(output_storage[0], 18.0f);
    EXPECT_FLOAT_EQ(output_storage[1], 13.0f);
}

std::vector<iv::Sample> render_sine(
    std::vector<iv::Sample> frequencies,
    float phase_offset,
    std::size_t block_size,
    std::int64_t seek_displacement = 0)
{
    std::vector<iv::Sample> phases(frequencies.size(), iv::Sample{phase_offset});
    std::vector<iv::Sample> output(frequencies.size());
    std::array inputs{
        sample_input_binding(phases), sample_input_binding(frequencies)};
    std::array outputs{sample_output_binding(output)};
    iv::SineOscillator node;
    iv::SineOscillator::State state;
    iv::TickContext<iv::SineOscillator> context{
        iv::details::TickPortBindings<iv::SineOscillator>{
            .continuous_inputs = inputs,
            .continuous_outputs = outputs,
        },
        48000, 0, std::as_writable_bytes(std::span{&state, 1}),
    };
    if (seek_displacement != 0) {
        // Establish real oscillator state before relocating Tick.
        iv::do_tick_block(node, iv::TickBlockContext<iv::SineOscillator>{
            context, iv::FractionalGlobalIndex::from_global(index(12345)), 1,
        });
    }
    for (std::size_t begin = 0; begin < frequencies.size(); begin += block_size) {
        for (auto& input : inputs) input.sequential_begin_index = begin;
        outputs[0].sequential_begin_index = begin;
        iv::do_tick_block(node, iv::TickBlockContext<iv::SineOscillator>{
            context,
            iv::FractionalGlobalIndex::from_global(index(12345 + seek_displacement).advanced_by(begin)),
            std::min(block_size, frequencies.size() - begin),
        });
    }
    return output;
}

TEST(SineOscillator, FrequencyAndPhaseOffsetUseNormalizedCycles)
{
    auto const output = render_sine(std::vector<iv::Sample>(4096, 440.0f), 0.25f, 256);
    for (std::size_t i = 0; i < output.size(); ++i) {
        auto const expected = std::sin(
            2.0 * std::numbers::pi * 440.0 * (i + 1) / 48000.0
            + 0.25 * std::numbers::pi);
        ASSERT_NEAR(output[i].value, expected, 1e-6) << "sample " << i;
    }
}

TEST(SineOscillator, FrequencyRampsPreservePhaseAcrossWrapsAndCallbackBoundaries)
{
    std::vector<iv::Sample> frequencies(4096);
    for (std::size_t i = 0; i < frequencies.size(); ++i) {
        // Hold, ramp up, hold, ramp down. Several phase wraps occur during
        // each ramp, including on the first change after a constant hold.
        float const value = i < 768 ? 265.0f
            : i < 1792 ? 265.0f + (i - 768) * (735.0f / 1024.0f)
            : i < 2560 ? 1000.0f
            : 1000.0f - (i - 2560) * (855.0f / 1536.0f);
        frequencies[i] = value;
    }
    auto const block_output = render_sine(frequencies, 0.25f, 256);
    auto const sliced_output = render_sine(frequencies, 0.25f, 37);
    double phase = 0.25 * std::numbers::pi;
    for (std::size_t i = 0; i < frequencies.size(); ++i) {
        phase += 2.0 * std::numbers::pi * frequencies[i].value / 48000.0;
        ASSERT_NEAR(block_output[i].value, std::sin(phase), 1e-6) << "sample " << i;
        ASSERT_FLOAT_EQ(sliced_output[i].value, block_output[i].value) << "sample " << i;
    }
}

TEST(SineOscillator, LongHeldFrequencyKeepsItsWaveformWhenItStartsChanging)
{
    for (auto const elapsed : {std::int64_t{48000 * 60}, std::int64_t{48000 * 3600}}) {
        std::vector<iv::Sample> frequencies(4096, 440.0f);
        for (std::size_t i = 2048; i < frequencies.size(); ++i) {
            frequencies[i] = 440.0f + (i - 2048) * (200.0f / 2048);
        }
        auto const output = render_sine(frequencies, 0.25f, 256, elapsed);
        long double phase = 0.25L * std::numbers::pi_v<long double>
            + 2.0L * std::numbers::pi_v<long double>
                * std::fmod(440.0L * elapsed / 48000, 1.0L);
        for (std::size_t i = 0; i < output.size(); ++i) {
            phase += 2.0L * std::numbers::pi_v<long double> * frequencies[i].value / 48000;
            ASSERT_NEAR(output[i].value, std::sin(phase), 1e-6)
                << "elapsed samples " << elapsed << ", sample " << i;
        }
    }
}

TEST(SineOscillator, BackwardSeekKeepsProducingTheHeldFrequency)
{
    constexpr std::int64_t seek_displacement = -480000 - 12345;
    constexpr float frequency = 3000.0f;
    constexpr float phase_offset = 0.25f;
    auto const output = render_sine(
        std::vector<iv::Sample>(512, frequency), phase_offset, 256, seek_displacement);
    for (std::size_t i = 0; i < output.size(); ++i) {
        auto const elapsed = seek_displacement + static_cast<std::int64_t>(i) + 1;
        auto const phase = 2.0 * frequency * elapsed / 48000.0 + phase_offset;
        ASSERT_NEAR(output[i].value, std::sin(std::numbers::pi * phase), 1e-6)
            << "sample " << i;
    }
}

TEST(SineOscillator, ZeroFrequencyHoldsPhaseAndResumesAtTheRequestedFrequency)
{
    std::vector<iv::Sample> frequencies(4096, 265.0f);
    for (std::size_t i = 1024; i < 3072; ++i) {
        frequencies[i] = i < 1792 ? 265.0f * (1792 - i) / 768.0f
            : i < 2304 ? 0.0f : 265.0f * (i - 2304) / 768.0f;
    }
    auto const output = render_sine(frequencies, 0.25f, 256);
    double phase = 0.25 * std::numbers::pi;
    for (std::size_t i = 0; i < output.size(); ++i) {
        phase += 2.0 * std::numbers::pi * frequencies[i].value / 48000;
        ASSERT_NEAR(output[i].value, std::sin(phase), 1e-6) << "sample " << i;
        if (i > 1792 && i < 2304) {
            ASSERT_FLOAT_EQ(output[i].value, output[1792].value) << "sample " << i;
        }
    }
}

struct RequestNode {
    std::size_t latency = 0;

    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"level", "Level"}, iv::InputAccess::sequential)};
    }
    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"signal", "Signal"}, iv::OutputProduction::sequential, iv::OutputRealization::buffered)};
    }
    std::size_t internal_latency() const { return latency; }
    std::optional<std::size_t> ttl_samples() const { return 64; }
    bool can_skip_block() const { return true; }
    void tick_block(auto const&) const {}
};

struct ReductionNode {
    inline static std::size_t fft_neutral_initializations = 0;

    static constexpr iv::Sample multiply_samples(
        iv::Sample left, iv::Sample right) noexcept
    {
        return left * right;
    }

    static constexpr void multiply_fft_bins(
        std::span<iv::FFTBin> destination,
        std::span<iv::FFTBin const> source) noexcept
    {
        for (std::size_t index = 0; index < destination.size(); ++index) {
            destination[index] *= source[index];
        }
    }

    static void initialize_fft_multiply_neutral(
        std::span<iv::FFTBin> destination) noexcept
    {
        ++fft_neutral_initializations;
        for (auto& bin : destination) bin = iv::FFTBin{1.0f, 0.0f};
    }

    static constexpr auto inputs()
    {
        return std::tuple{
            iv::event_input(
                {"event", "Event"}, iv::EventTypeId::trigger, iv::InputAccess::sequential),
            iv::input<iv::Sample>({"region", "Region"}, iv::InputAccess::region, iv::InputContentAccess::complete_buffer),
            iv::input<iv::Sample, iv::FFTBlock>(
                {"product", "Product"},
                iv::InputAccess::sequential,
                {
                    .neutral_value = 1.0f,
                    .combine_values = &multiply_samples,
                },
                {
                    .neutral_value = &initialize_fft_multiply_neutral,
                    .combine_values = &multiply_fft_bins,
                }),
        };
    }

    static constexpr auto outputs() { return std::tuple{}; }
    void tick_block(auto const&) const {}
};

struct OrderingConstraintShape {
    static constexpr auto inputs()
    {
        return std::tuple{
            iv::input<iv::Sample>({"region_in", "Region in"}, iv::InputAccess::region),
            iv::input<iv::Sample>({"coverage_in", "Coverage in"}, iv::InputAccess::coverage),
            iv::event_input(
                {"event_region_in", "Event region in"}, iv::EventTypeId::trigger,
                iv::InputAccess::region),
            iv::event_input(
                {"event_coverage_in", "Event coverage in"}, iv::EventTypeId::trigger,
                iv::InputAccess::coverage),
        };
    }

    static constexpr auto outputs()
    {
        return std::tuple{
            iv::output<iv::Sample>(
                {"region_out", "Region out"}, iv::OutputProduction::region),
            iv::output<iv::Sample>(
                {"coverage_out", "Coverage out"}, iv::OutputProduction::coverage),
            iv::event_output(
                {"event_region_out", "Event region out"}, iv::EventTypeId::trigger,
                iv::OutputProduction::region),
            iv::event_output(
                {"event_coverage_out", "Event coverage out"}, iv::EventTypeId::trigger,
                iv::OutputProduction::coverage),
        };
    }
};

template<class Context>
concept RegionInputHasOrdering = requires(Context const& context) {
    context.template input<"region_in">().ordering();
};

template<class Context>
concept CoverageInputHasOrdering = requires(Context const& context) {
    context.template input<"coverage_in">().ordering();
};

template<class Context>
concept EventRegionInputHasOrdering = requires(Context const& context) {
    context.template input<"event_region_in">().ordering();
};

template<class Context>
concept EventCoverageInputHasOrdering = requires(Context const& context) {
    context.template input<"event_coverage_in">().ordering();
};

template<class Context>
concept RegionOutputHasOrdering = requires(Context const& context) {
    context.template output<"region_out">().ordering();
};

template<class Context>
concept CoverageOutputHasOrdering = requires(Context const& context) {
    context.template output<"coverage_out">().ordering();
};

template<class Context>
concept EventRegionOutputHasOrdering = requires(Context const& context) {
    context.template output<"event_region_out">().ordering();
};

template<class Context>
concept EventCoverageOutputHasOrdering = requires(Context const& context) {
    context.template output<"event_coverage_out">().ordering();
};

using OrderingConstraintContext =
    iv::ConstrainPortsContext<OrderingConstraintShape>;

static_assert(!RegionInputHasOrdering<OrderingConstraintContext>);
static_assert(CoverageInputHasOrdering<OrderingConstraintContext>);
static_assert(!EventRegionInputHasOrdering<OrderingConstraintContext>);
static_assert(EventCoverageInputHasOrdering<OrderingConstraintContext>);
static_assert(!RegionOutputHasOrdering<OrderingConstraintContext>);
static_assert(CoverageOutputHasOrdering<OrderingConstraintContext>);
static_assert(!EventRegionOutputHasOrdering<OrderingConstraintContext>);
static_assert(EventCoverageOutputHasOrdering<OrderingConstraintContext>);

struct ReplayableNode {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;
    std::size_t latency = 0;

    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"input", "Input"}, iv::InputAccess::sequential)};
    }
    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"output", "Output"}, iv::OutputProduction::sequential)};
    }
    void tick(iv::TickSampleContext<ReplayableNode> const&) const {}
    std::size_t internal_latency() const { return latency; }
};

struct ReplayWithState {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;
    struct State {};
    void tick(iv::TickSampleContext<ReplayWithState> const&) const {}
};

struct ReplayWithInputHistory {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;
    static constexpr auto inputs()
    {
        return std::array{iv::input<iv::Sample>({"input", "Input"}, iv::InputAccess::sequential)};
    }
    void constrain_ports(
        iv::ConstrainPortsContext<ReplayWithInputHistory>& ctx) const
    {
        ctx.input<"input">().history() = 1;
    }
    void tick(iv::TickSampleContext<ReplayWithInputHistory> const&) const {}
};

struct ReplayWithOutputLatency {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;
    static constexpr auto outputs()
    {
        return std::array{iv::output<iv::Sample>({"output", "Output"}, iv::OutputProduction::sequential)};
    }
    void constrain_ports(
        iv::ConstrainPortsContext<ReplayWithOutputLatency>& ctx) const
    {
        ctx.output<"output">().latency() = 1;
    }
    void tick(iv::TickSampleContext<ReplayWithOutputLatency> const&) const {}
};

static_assert(iv::details::replay_declaration_is_valid_v<ReplayableNode>);
static_assert(!iv::details::replay_declaration_is_valid_v<ReplayWithState>);
static_assert(iv::details::replay_declaration_is_valid_v<ReplayWithInputHistory>);
static_assert(iv::details::replay_declaration_is_valid_v<ReplayWithOutputLatency>);

TEST(NodeBuildRequest, ValidatesAndReflectsIntrinsicReplayability)
{
    ReplayableNode node{};
    auto request = iv::details::make_node_build_request(node);
    ASSERT_NE(request.compiler_record, nullptr);
    EXPECT_EQ(request.compiler_record->replay_mode, iv::TickReplayMode::enabled);
    auto storage = iv::details::copy_node_config_bytes(
        request.config, request.config_size, request.config_alignment);
    auto description = iv::details::materialize_node_description(
        request, std::move(storage));
    EXPECT_EQ(description.replay_mode, iv::TickReplayMode::enabled);
    EXPECT_FALSE(description.operations.runtime.has_propagate_forward_coverage);
    EXPECT_FALSE(description.operations.runtime.has_propagate_reverse_coverage);
    EXPECT_EQ(description.internal_latency_samples, 0u);
    EXPECT_TRUE(iv::is_sequential_output(description.outputs().front()));

    ReplayableNode delayed{.latency = 1};
    auto delayed_request = iv::details::make_node_build_request(delayed);
    auto delayed_storage = iv::details::copy_node_config_bytes(
        delayed_request.config, delayed_request.config_size,
        delayed_request.config_alignment);
    EXPECT_THROW(
        iv::details::materialize_node_description(
            delayed_request, std::move(delayed_storage)),
        std::invalid_argument);
}

template<class Config>
concept HasSampleRange = requires(Config const& config) { config.min; config.max; };
template<class Config>
concept HasDefaultValue = requires(Config const& config) {
    config.default_value;
};
template<class Config>
concept HasNeutralValue = requires(Config const& config) {
    config.neutral_value;
};
template<class Config>
concept HasCombineValues = requires(Config const& config) {
    config.combine_values;
};
template<class Config>
concept HasHistory = requires(Config const& config) { config.history; };
template<class Config>
concept HasLatency = requires(Config const& config) { config.latency; };
template<class Config>
concept HasRetention = requires(Config const& config) { config.realization; };

static_assert(std::same_as<
    decltype(iv::input<iv::Sample>(iv::PortNames::generated(), iv::InputAccess::sequential)),
    iv::SequentialInputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::input<iv::Sample>(iv::PortNames::generated())),
    iv::SequentialInputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::input<iv::Sample>(
        iv::PortNames::generated(), iv::SampleContinuousValueExtension::SequentialInputOptions{})),
    iv::SequentialInputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::input<iv::Sample>(iv::PortNames::generated(), iv::InputAccess::coverage)),
    iv::CoverageInputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::event_input(iv::PortNames::generated(), iv::EventTypeId::empty, iv::InputAccess::sequential)),
    iv::SequentialEventInputConfig>);
static_assert(std::same_as<
    decltype(iv::event_input(iv::PortNames::generated(), iv::EventTypeId::empty, iv::InputAccess::coverage)),
    iv::CoverageEventInputConfig>);
static_assert(std::same_as<
    decltype(iv::output<iv::Sample>(iv::PortNames::generated(), iv::OutputProduction::sequential)),
    iv::SequentialOutputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::output<iv::Sample>(iv::PortNames::generated())),
    iv::SequentialOutputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::output<iv::Sample>(iv::PortNames::generated(), iv::OutputRealization::buffered)),
    iv::SequentialOutputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::output<iv::Sample>(
        iv::PortNames::generated(), iv::SampleContinuousValueExtension::SequentialOutputOptions{})),
    iv::SequentialOutputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::output<iv::Sample>(iv::PortNames::generated(), iv::OutputProduction::coverage)),
    iv::CoverageOutputConfig<iv::Sample>>);
static_assert(std::same_as<
    decltype(iv::event_output(iv::PortNames::generated(), iv::EventTypeId::empty, iv::OutputProduction::sequential)),
    iv::SequentialEventOutputConfig>);
static_assert(std::same_as<
    decltype(iv::event_output(iv::PortNames::generated(), iv::EventTypeId::empty, iv::OutputProduction::coverage)),
    iv::CoverageEventOutputConfig>);
static_assert(HasSampleRange<
    iv::SampleContinuousValueExtension::SequentialInputOptions>);
static_assert(HasDefaultValue<
    iv::SampleContinuousValueExtension::SequentialInputOptions>);
static_assert(HasDefaultValue<
    iv::FractionalGlobalIndexContinuousValueExtension::SequentialInputOptions>);
static_assert(!HasDefaultValue<
    iv::FFTBlockContinuousValueExtension::SequentialInputOptions>);
static_assert(!HasSampleRange<
    iv::FFTBlockContinuousValueExtension::SequentialInputOptions>);
static_assert(!HasDefaultValue<
    iv::FFTBlockContinuousValueExtension::SequentialInputMetadata>);
static_assert(!HasSampleRange<
    iv::FFTBlockContinuousValueExtension::SequentialInputMetadata>);
static_assert(HasNeutralValue<
    iv::SampleContinuousValueExtension::SequentialInputOptions>);
static_assert(HasNeutralValue<
    iv::FractionalGlobalIndexContinuousValueExtension::SequentialInputOptions>);
static_assert(HasNeutralValue<
    iv::FFTBlockContinuousValueExtension::SequentialInputOptions>);
static_assert(!HasNeutralValue<
    iv::FFTBlockContinuousValueExtension::SequentialInputMetadata>);
static_assert(std::same_as<
    decltype(iv::FFTBlockContinuousValueExtension::SequentialInputOptions{}
        .neutral_value),
    iv::FFTBlockContinuousValueExtension::neutral_value_type>);
static_assert(HasCombineValues<
    iv::SampleContinuousValueExtension::SequentialInputOptions>);
static_assert(HasCombineValues<
    iv::FractionalGlobalIndexContinuousValueExtension::SequentialInputOptions>);
static_assert(HasCombineValues<
    iv::FFTBlockContinuousValueExtension::SequentialInputOptions>);
static_assert(!HasSampleRange<iv::SequentialEventInputConfig>);
static_assert(!HasHistory<iv::SequentialInputConfig<iv::Sample>>);
static_assert(!HasHistory<iv::SequentialOutputConfig<iv::Sample>>);
static_assert(!HasLatency<iv::SequentialOutputConfig<iv::Sample>>);
static_assert(!HasHistory<iv::CoverageInputConfig<iv::Sample>>);
static_assert(!HasLatency<iv::CoverageOutputConfig<iv::Sample>>);
static_assert(HasRetention<iv::SequentialOutputConfig<iv::Sample>>);
static_assert(HasRetention<iv::SequentialEventOutputConfig>);
static_assert(iv::is_random_access(iv::input<iv::Sample>({"background", "Background"}, iv::InputAccess::coverage)));
static_assert(iv::is_random_access_output(iv::event_output({"background", "Background"}, iv::EventTypeId::trigger, iv::OutputProduction::coverage)));
static_assert(!iv::is_buffered(iv::output<iv::Sample>({"ephemeral", "Ephemeral"}, iv::OutputProduction::coverage)));
static_assert(iv::is_buffered(iv::output<iv::Sample>({"persisted", "Persisted"}, iv::OutputProduction::coverage, iv::OutputRealization::buffered)));
static_assert(iv::is_buffered(iv::output<iv::Sample>({"persisted", "Persisted"}, iv::OutputProduction::sequential, iv::OutputRealization::buffered)));
static_assert(iv::is_buffered(
    iv::output<iv::Sample>({"persisted", "Persisted"}, iv::OutputRealization::buffered)));

TEST(NodeBuildRequest, SimpleIirCutoffDeclaresItsNormalizedRange)
{
    for (auto const& inputs : {
             iv::SimpleIirHighPass::inputs(),
             iv::SimpleIirLowPass::inputs(),
         }) {
        ASSERT_EQ(inputs[1].name, "cutoff");
        auto const& options = std::get<0>(inputs[1].options);
        EXPECT_FLOAT_EQ(options.min, 0.0f);
        EXPECT_FLOAT_EQ(options.max, 1.0f);
    }
    EXPECT_FLOAT_EQ(iv::SimpleIirHighPass::minimum_cutoff_hz, 20.0f);
    EXPECT_FLOAT_EQ(iv::SimpleIirHighPass::maximum_cutoff_hz, 20'000.0f);
    EXPECT_FLOAT_EQ(iv::SimpleIirLowPass::minimum_cutoff_hz, 20.0f);
    EXPECT_FLOAT_EQ(iv::SimpleIirLowPass::maximum_cutoff_hz, 20'000.0f);
}

TEST(NodeBuildRequest, IirFiltersRetainTheirPreviousOutputSample)
{
    auto check = [](auto const& node) {
        auto const description = iv::details::reflect_node(node);
        auto const& histories = description.port_constraints.history_anchors;
        auto const output_history = std::ranges::find(histories,
            iv::PortConstraintRef{iv::PortConstraintDirection::output, iv::PortKind::sample, 0},
            &iv::PortHistoryAnchorConstraint::port);
        ASSERT_NE(output_history, histories.end());
        EXPECT_EQ(output_history->value, 1u);
    };
    check(iv::SimpleIirLowPass{});
    check(iv::SimpleIirHighPass{});
    check(iv::WhackIirThing{});
}

TEST(NodeBuildRequest, PersistedTickContinuousOutputReflectsAsInterleaved)
{
    auto const erased = iv::erase_port_config(iv::output<iv::Sample>(
        {"recording", "Recording"},
        iv::OutputRealization::buffered,
        {.channel_layout = iv::ChannelLayout{
            .channel_type = iv::ChannelTypeId::stereo,
            .sample_layout = iv::SampleStreamLayout::planar,
        }}));
    auto const& continuous = std::get<iv::ContinuousOutputProperties>(
        erased.kind);
    EXPECT_EQ(continuous.channel_layout.channel_type,
        iv::ChannelTypeId::stereo);
    EXPECT_EQ(continuous.channel_layout.sample_layout,
        iv::SampleStreamLayout::interleaved);
}

TEST(NodeBuildRequest, MaterializesHostOwnedDescriptionFromTypeSpecificCallback)
{
    RequestNode source{
        .latency = 17,
    };
    auto request = iv::details::make_node_build_request(source);
    auto storage = iv::details::copy_node_config_bytes(
        request.config, request.config_size, request.config_alignment);
    auto description = iv::details::materialize_node_description(
        request, std::move(storage));

    ASSERT_NE(description.node_storage.get(), nullptr);
    EXPECT_NE(description.node_storage.get(), static_cast<void const*>(std::addressof(source)));
    EXPECT_EQ(description.operations.runtime.node_data, description.node_storage.get());
    EXPECT_EQ(description.code_key, iv::details::node_code_key_v<RequestNode>);
    EXPECT_EQ(description.type_name, iv::details::clang_type_name<RequestNode>());
    ASSERT_EQ(description.inputs().size(), 1u);
    EXPECT_EQ(description.inputs().front().name, "level");
    ASSERT_EQ(description.outputs().size(), 1u);
    EXPECT_EQ(description.outputs().front().name, "signal");
    EXPECT_TRUE(iv::is_buffered(description.outputs().front()));
    EXPECT_EQ(description.internal_latency(), 17u);
    ASSERT_TRUE(description.ttl_samples().has_value());
    EXPECT_EQ(*description.ttl_samples(), 64u);
    EXPECT_TRUE(description.can_skip_block());
}

TEST(NodeBuildRequest, RetainsTypedSequentialReductionOperationsInCompilerRecord)
{
    auto const operations =
        iv::details::node_compiler_operations<ReductionNode>();
    ASSERT_NE(operations.initialize_sequential_input, nullptr);
    ASSERT_NE(operations.combine_sequential_input_values, nullptr);

    std::array<iv::Sample, 3> sample_destination{};
    std::array<iv::Sample, 3> sample_source{2.0f, 3.0f, 4.0f};
    EXPECT_TRUE(operations.initialize_sequential_input(
        1,
        iv::ContinuousValueTypeId::sample,
        iv::details::SequentialInputInitialization::neutral,
        reinterpret_cast<std::byte*>(sample_destination.data()),
        sizeof(sample_destination),
        1));
    EXPECT_EQ(sample_destination,
        (std::array<iv::Sample, 3>{1.0f, 1.0f, 1.0f}));
    EXPECT_TRUE(operations.combine_sequential_input_values(
        1,
        iv::ContinuousValueTypeId::sample,
        reinterpret_cast<std::byte*>(sample_destination.data()),
        reinterpret_cast<std::byte const*>(sample_source.data()),
        sizeof(sample_destination),
        1));
    EXPECT_EQ(sample_destination, sample_source);

    std::array<iv::FFTBin, 6> fft_destination{};
    std::array<iv::FFTBin, 6> fft_source{
        iv::FFTBin{2.0f, 0.0f},
        iv::FFTBin{3.0f, 0.0f},
        iv::FFTBin{4.0f, 0.0f},
        iv::FFTBin{5.0f, 0.0f},
        iv::FFTBin{6.0f, 0.0f},
        iv::FFTBin{7.0f, 0.0f},
    };
    ReductionNode::fft_neutral_initializations = 0;
    EXPECT_TRUE(operations.initialize_sequential_input(
        1,
        iv::ContinuousValueTypeId::fft_block,
        iv::details::SequentialInputInitialization::neutral,
        reinterpret_cast<std::byte*>(fft_destination.data()),
        sizeof(fft_destination),
        3));
    EXPECT_EQ(ReductionNode::fft_neutral_initializations, 2u);
    EXPECT_EQ(fft_destination,
        (std::array<iv::FFTBin, 6>{
            iv::FFTBin{1.0f, 0.0f},
            iv::FFTBin{1.0f, 0.0f},
            iv::FFTBin{1.0f, 0.0f},
            iv::FFTBin{1.0f, 0.0f},
            iv::FFTBin{1.0f, 0.0f},
            iv::FFTBin{1.0f, 0.0f},
        }));
    EXPECT_TRUE(operations.combine_sequential_input_values(
        1,
        iv::ContinuousValueTypeId::fft_block,
        reinterpret_cast<std::byte*>(fft_destination.data()),
        reinterpret_cast<std::byte const*>(fft_source.data()),
        sizeof(fft_destination),
        3));
    EXPECT_EQ(fft_destination, fft_source);

    auto const default_fft_options =
        iv::FFTBlockContinuousValueExtension::SequentialInputOptions{};
    fft_destination.fill(iv::FFTBin{9.0f, -4.0f});
    EXPECT_TRUE(
        iv::FFTBlockContinuousValueExtension::initialize_sequential_neutral(
            default_fft_options, fft_destination, 3));
    EXPECT_EQ(fft_destination, (std::array<iv::FFTBin, 6>{}));

    EXPECT_FALSE(operations.initialize_sequential_input(
        0,
        iv::ContinuousValueTypeId::sample,
        iv::details::SequentialInputInitialization::neutral,
        reinterpret_cast<std::byte*>(sample_destination.data()),
        sizeof(sample_destination),
        1));
}

TEST(IndexCoverage, CanonicalizesAndCoalescesRanges)
{
    auto selected = index_coverage({
        {40, 50}, {10, 20}, {18, 30}, {30, 35}, {70, 70},
    });

    ASSERT_EQ(selected.size(), 2u);
    EXPECT_EQ(selected, index_coverage({{10, 35}, {40, 50}}));
    EXPECT_TRUE(selected.contains(index(12)));
    EXPECT_FALSE(selected.contains(index(35)));
    EXPECT_TRUE(selected.contains(range(12, 34)));
    EXPECT_FALSE(selected.contains(range(25, 45)));
}

TEST(IndexCoverage, IncludeExcludeIntersectionAndDifferenceStayCanonical)
{
    auto selected = index_coverage({{10, 20}, {30, 40}});
    selected.include(range(20, 30));
    ASSERT_EQ(selected.size(), 1u);
    EXPECT_EQ(selected, index_coverage({{10, 40}}));

    selected.exclude(range(15, 35));
    ASSERT_EQ(selected.size(), 2u);
    EXPECT_EQ(selected, index_coverage({{10, 15}, {35, 40}}));

    auto const other = index_coverage({{12, 38}, {50, 60}});
    EXPECT_EQ(selected.intersection(other),
        index_coverage({{12, 15}, {35, 38}}));
    EXPECT_EQ(other.difference(selected),
        index_coverage({{15, 35}, {50, 60}}));
}

TEST(IndexCoverage, CopiesShareAnImmutableValueUntilMutation)
{
    auto const original = index_coverage({{-20, -10}, {10, 20}});
    auto changed = original;

    changed.include(range(-10, 10));
    ASSERT_EQ(changed.size(), 1u);
    EXPECT_EQ(changed, index_coverage({{-20, 20}}));

    ASSERT_EQ(original.size(), 2u);
    EXPECT_EQ(original, index_coverage({{-20, -10}, {10, 20}}));

    changed.exclude(range(-5, 5));
    EXPECT_EQ(changed, index_coverage({{-20, -5}, {5, 20}}));
    EXPECT_EQ(original, index_coverage({{-20, -10}, {10, 20}}));
}

TEST(IndexCoverage, CircularRangesSplitOnlyAtTheSignedOrderingSeam)
{
    auto const begin = index(std::numeric_limits<std::int64_t>::max() - 1);
    iv::IndexCoverage selected{iv::GlobalIndexRange{begin, 4}};

    ASSERT_EQ(selected.size(), 2u);
    EXPECT_EQ(selected, (iv::IndexCoverage{
        iv::GlobalIndexRange{
            index(std::numeric_limits<std::int64_t>::min()), 2},
        iv::GlobalIndexRange{begin, 2},
    }));
    for (std::uint64_t offset = 0; offset < 4; ++offset) {
        EXPECT_TRUE(selected.contains(begin.advanced_by(offset)));
    }

    selected.exclude(iv::GlobalIndexRange{begin.advanced_by(1), 2});
    EXPECT_TRUE(selected.contains(begin));
    EXPECT_FALSE(selected.contains(begin.advanced_by(1)));
    EXPECT_FALSE(selected.contains(begin.advanced_by(2)));
    EXPECT_TRUE(selected.contains(begin.advanced_by(3)));
}

TEST(IndexCoverage, RepresentsTheWholeDomainWithoutAFullDomainRangeSentinel)
{
    constexpr auto half = iv::GlobalIndex::extent_type{1} << 63;
    iv::IndexCoverage full;
    full.include(iv::GlobalIndexRange{
        iv::GlobalIndex::from_signed(
            std::numeric_limits<std::int64_t>::min()),
        half,
    });
    full.include(iv::GlobalIndexRange{
        iv::GlobalIndex::from_signed(0), half});

    EXPECT_EQ(full.size(), 2u);
    EXPECT_TRUE(full.contains(iv::GlobalIndex::from_signed(
        std::numeric_limits<std::int64_t>::min())));
    EXPECT_TRUE(full.contains(iv::GlobalIndex::from_signed(-1)));
    EXPECT_TRUE(full.contains(iv::GlobalIndex::from_signed(0)));
    EXPECT_TRUE(full.contains(iv::GlobalIndex::from_signed(
        std::numeric_limits<std::int64_t>::max())));
    EXPECT_TRUE(full.contains(iv::GlobalIndexRange{}));
    EXPECT_FALSE(full.intersects(iv::GlobalIndexRange{}));

    full.exclude(iv::GlobalIndexRange{
        iv::GlobalIndex::from_signed(-2), 4});
    EXPECT_TRUE(full.contains(iv::GlobalIndex::from_signed(-3)));
    EXPECT_FALSE(full.contains(iv::GlobalIndex::from_signed(-2)));
    EXPECT_FALSE(full.contains(iv::GlobalIndex::from_signed(-1)));
    EXPECT_FALSE(full.contains(iv::GlobalIndex::from_signed(0)));
    EXPECT_FALSE(full.contains(iv::GlobalIndex::from_signed(1)));
    EXPECT_TRUE(full.contains(iv::GlobalIndex::from_signed(2)));
}

struct BackgroundSource {
    struct State {
        int calls = 0;
        std::size_t sample_rate = 0;
    };

    static constexpr auto outputs()
    {
        return std::array {iv::output<iv::Sample>({"signal", "Signal"}, iv::OutputProduction::coverage)};
    }

    void tock_coverage(iv::TockCoverageContext<BackgroundSource>& ctx) const
    {
        ++ctx.state().calls;
        ctx.state().sample_rate = ctx.sample_rate;
    }
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundSource>& ctx) const
    {
        std::array const regions{range(10, 20)};
        ctx.output<"signal">().publish(regions);
    }
};

struct BackgroundTransform {
    mutable std::size_t tock_sample_rate = 0;
    mutable std::size_t forward_sample_rate = 0;
    mutable std::size_t reverse_sample_rate = 0;

    static constexpr auto inputs()
    {
        return std::tuple {
            iv::input<iv::Sample>({"samples", "Samples"}, iv::InputAccess::coverage),
            iv::event_input({"events", "Events"}, iv::EventTypeId::trigger, iv::InputAccess::coverage),
        };
    }

    static constexpr auto outputs()
    {
        return std::tuple {
            iv::output<iv::Sample>({"samples_out", "Samples out"}, iv::OutputProduction::coverage, iv::OutputRealization::computed),
            iv::event_output(
                {"events_out", "Events out"}, iv::EventTypeId::trigger,
                iv::OutputProduction::coverage,
                iv::OutputRealization::buffered),
        };
    }

    void tock_coverage(iv::TockCoverageContext<BackgroundTransform>& context) const
    {
        tock_sample_rate = context.sample_rate;
    }
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<BackgroundTransform>& ctx) const
    {
        forward_sample_rate = ctx.sample_rate;
        ctx.output<"samples_out">().publish(
            ctx.input<"samples">().regions());
        ctx.output<"samples_out">().change(ctx.input<"samples">().changed());
        ctx.output<"events_out">().publish(
            ctx.input<"events">().regions());
        ctx.output<"events_out">().change(ctx.input<"events">().changed());
    }
    void propagate_reverse_coverage(
        iv::PropagateReverseCoverageContext<BackgroundTransform>& ctx) const
    {
        reverse_sample_rate = ctx.sample_rate;
        ctx.input<"samples">().require(ctx.output<"samples_out">().required_positions());
        ctx.input<"events">().require(ctx.output<"events_out">().required());
    }
};

template<class Context>
concept ContinuousForwardOutputPublishesPositionalCoverage = requires(
    Context const& context,
    iv::IndexCoverage const& coverage) {
    context.template output<"samples_out">().publish_coverage(coverage);
};

template<class Context>
concept EventForwardOutputPublishesRegionList = requires(
    Context const& context,
    std::span<iv::GlobalIndexRange const> regions) {
    context.template output<"events_out">().publish(regions);
};

template<class Context>
concept ContinuousForwardInputExposesRegions = requires(
    Context const& context) {
    context.template input<"samples">().regions();
};

template<class Context>
concept EventForwardInputExposesRegions = requires(Context const& context) {
    context.template input<"events">().regions();
};

using BackgroundTransformForwardContext =
    iv::PropagateForwardCoverageContext<BackgroundTransform>;

static_assert(!ContinuousForwardOutputPublishesPositionalCoverage<
    BackgroundTransformForwardContext>);
static_assert(EventForwardOutputPublishesRegionList<
    BackgroundTransformForwardContext>);
static_assert(ContinuousForwardInputExposesRegions<
    BackgroundTransformForwardContext>);
static_assert(EventForwardInputExposesRegions<
    BackgroundTransformForwardContext>);

using OrderingConstraintForwardContext =
    iv::PropagateForwardCoverageContext<OrderingConstraintShape>;

template<class Context>
concept EventRegionOutputPublishesOneRange = requires(
    Context const& context, iv::GlobalIndexRange region) {
    context.template output<"event_region_out">().publish(region);
};

template<class Context>
concept EventRegionOutputPublishesRangeList = requires(
    Context const& context,
    std::span<iv::GlobalIndexRange const> regions) {
    context.template output<"event_region_out">().publish(regions);
};

template<class Context>
concept EventCoverageOutputPublishesOneRange = requires(
    Context const& context, iv::GlobalIndexRange region) {
    context.template output<"event_coverage_out">().publish(region);
};

template<class Context>
concept EventCoverageOutputPublishesRangeList = requires(
    Context const& context,
    std::span<iv::GlobalIndexRange const> regions) {
    context.template output<"event_coverage_out">().publish(regions);
};

static_assert(EventRegionOutputPublishesOneRange<
    OrderingConstraintForwardContext>);
static_assert(!EventRegionOutputPublishesRangeList<
    OrderingConstraintForwardContext>);
static_assert(!EventCoverageOutputPublishesOneRange<
    OrderingConstraintForwardContext>);
static_assert(EventCoverageOutputPublishesRangeList<
    OrderingConstraintForwardContext>);

struct BackgroundInputOnly {
    static constexpr auto inputs()
    {
        return std::tuple {
            iv::input<iv::Sample>({"samples", "Samples"}, iv::InputAccess::coverage, iv::InputContentAccess::complete_buffer),
            iv::event_input({"events", "Events"}, iv::EventTypeId::trigger, iv::InputAccess::coverage, iv::InputContentAccess::complete_buffer),
        };
    }
    void tick_block(iv::TickBlockContext<BackgroundInputOnly> const&) const {}
};

struct BackgroundFFTRegionTransform {
    static constexpr auto inputs()
    {
        return std::array{
            iv::input<iv::FFTBlock>({"in", "In"}, iv::InputAccess::region),
        };
    }

    static constexpr auto outputs()
    {
        return std::array{
            iv::output<iv::FFTBlock>({"out", "Out"}, iv::OutputProduction::region),
        };
    }

    void constrain_ports(
        iv::ConstrainPortsContext<BackgroundFFTRegionTransform>& context) const
    {
        context.input<"in">().size() = 2;
        context.output<"out">().size() = 2;
    }

    void tock_coverage(
        iv::TockCoverageContext<BackgroundFFTRegionTransform>& context) const
    {
        auto input = context.input<"in">().region();
        for (auto run : context.output<"out">().prepared_runs()) {
            IV_ASSERT(input.range() == run.region_range(),
                "FFT Region test received mismatched ranges");
            for (std::size_t slot = 0; slot < run.size(); ++slot)
                std::ranges::copy(input.at(run.position(slot)), run.value(slot).begin());
        }
    }

    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<
            BackgroundFFTRegionTransform>& context) const
    {
        auto const regions = context.input<"in">().regions();
        IV_ASSERT(regions.size() == 1,
            "FFT Region input propagation lost its Region");
        context.output<"out">().publish(regions.front());
    }

    void propagate_reverse_coverage(
        iv::PropagateReverseCoverageContext<
            BackgroundFFTRegionTransform>& context) const
    {
        context.input<"in">().require(context.output<"out">().required_positions());
    }
};

template<typename Context>
concept RegionReverseInputAcceptsCoverage = requires(
    Context const& context,
    iv::IndexCoverage const& coverage) {
    context.template input<"in">().require(coverage);
};

template<typename Context>
concept RegionReverseInputAcceptsRegion = requires(
    Context const& context,
    iv::GlobalIndexRange region) {
    context.template input<"in">().require(region);
};

using BackgroundFFTRegionReverseContext =
    iv::PropagateReverseCoverageContext<BackgroundFFTRegionTransform>;

static_assert(!RegionReverseInputAcceptsCoverage<
    BackgroundFFTRegionReverseContext>);
static_assert(RegionReverseInputAcceptsRegion<
    BackgroundFFTRegionReverseContext>);
static_assert(std::same_as<
    decltype(std::declval<BackgroundFFTRegionReverseContext const&>()
        .template output<"out">().required_positions()),
    iv::SamplePositionsView>);

using BackgroundCoverageReverseContext =
    iv::PropagateReverseCoverageContext<BackgroundTransform>;

static_assert(requires(
    BackgroundCoverageReverseContext const& context,
    iv::SamplePositionsView positions) {
    context.template input<"samples">().require(positions);
});
static_assert(std::same_as<
    decltype(std::declval<BackgroundCoverageReverseContext const&>()
        .template output<"samples_out">().required_positions()),
    iv::SamplePositionsView>);

struct MissingBackgroundTock {
    static constexpr auto outputs()
    {
        return std::array {iv::output<iv::Sample>({"output", "Output"}, iv::OutputProduction::coverage)};
    }
};

struct StrayTock {
    void tock_coverage(iv::TockCoverageContext<StrayTock>&) const {}
};

struct StrayForward {
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<StrayForward>&) const {}
};

struct StrayReverse {
    static constexpr auto outputs()
    {
        return std::array {iv::output<iv::Sample>({"output", "Output"}, iv::OutputProduction::coverage)};
    }
    void tock_coverage(iv::TockCoverageContext<StrayReverse>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<StrayReverse>&) const {}
    void propagate_reverse_coverage(
        iv::PropagateReverseCoverageContext<StrayReverse>&) const {}
};

struct PersistedRealtimeNode {
    static constexpr auto outputs()
    {
        return std::tuple {
            iv::output<iv::Sample>({"samples", "Samples"}, iv::OutputProduction::sequential, iv::OutputRealization::buffered),
            iv::event_output(
                {"events", "Events"}, iv::EventTypeId::trigger,
                iv::OutputProduction::sequential,
                iv::OutputRealization::buffered),
        };
    }

    void tick_block(
        iv::TickBlockContext<PersistedRealtimeNode> const& context) const
    {
        auto samples = context.output<0>();
        for (std::size_t i = 0; i < context.block_size; ++i) {
            samples[i] = static_cast<float>(i);
        }
        context.output<1>().push(iv::TriggerEvent{}, 2);
    }
};

struct DispositionNode {
    bool void_outputs = false;

    static constexpr auto outputs()
    {
        return std::tuple {
            iv::output<iv::Sample>({"samples", "Samples"}, iv::OutputProduction::sequential, iv::OutputRealization::buffered),
            iv::event_output(
                {"events", "Events"}, iv::EventTypeId::trigger,
                iv::OutputProduction::sequential,
                iv::OutputRealization::buffered),
        };
    }

    void tick_block(
        iv::TickBlockContext<DispositionNode> const& context) const
    {
        if (!void_outputs) return;
        context.output<"samples">().write_void();
        context.output<"events">().write_void();
    }
};

struct EmptyPersistedEventBlockNode {
    static constexpr auto outputs()
    {
        return std::array {iv::event_output(
            {"events", "Events"}, iv::EventTypeId::trigger,
            iv::OutputProduction::sequential,
            iv::OutputRealization::buffered)};
    }

    void tick_block(
        iv::TickBlockContext<EmptyPersistedEventBlockNode> const& context) const
    {
        context.output<"events">().push_block({});
    }
};

struct DefaultSkippedPersistedNode {
    static constexpr auto outputs()
    {
        return std::tuple {
            iv::output<iv::Sample>({"samples", "Samples"}, iv::OutputProduction::sequential, iv::OutputRealization::buffered),
            iv::event_output(
                {"events", "Events"}, iv::EventTypeId::trigger,
                iv::OutputProduction::sequential,
                iv::OutputRealization::buffered),
        };
    }

    void tick_block(
        iv::TickBlockContext<DefaultSkippedPersistedNode> const&) const
    {}
};

struct EphemeralOutputNode {
    static constexpr auto outputs()
    {
        return std::tuple {
            iv::output<iv::Sample>({"samples", "Samples"}, iv::OutputProduction::sequential),
            iv::event_output({"events", "Events"}, iv::EventTypeId::trigger, iv::OutputProduction::sequential),
        };
    }

    void tick_block(
        iv::TickBlockContext<EphemeralOutputNode> const& context) const
    {
        context.output<"samples">()[0] = 1.0f;
        context.output<"events">().push(iv::TriggerEvent{}, 0);
    }
};

struct EventTickAccessShapeNode {
    static constexpr auto inputs()
    {
        return std::tuple{iv::event_input(
            {"in", "In"}, iv::EventTypeId::trigger, iv::InputAccess::sequential)};
    }

    static constexpr auto outputs()
    {
        return std::tuple{iv::event_output(
            {"out", "Out"}, iv::EventTypeId::trigger, iv::OutputProduction::sequential)};
    }
};

template<class Access>
concept HasEventSubrange = requires(
    Access const& access, iv::GlobalIndex begin) {
    access.events(begin, std::size_t{});
};

template<class Access>
concept HasCurrentEvents = requires(Access const& access) {
    access.events();
};

template<class Access>
concept HasEventOffsetPush = requires(Access const& access) {
    access.push(iv::TriggerEvent{}, std::size_t{});
};

template<class Access>
concept HasCurrentEventPush = requires(Access const& access) {
    access.push(iv::TriggerEvent{});
};

template<class Access>
concept HasEventBlockPush = requires(
    Access const& access, iv::BlockView<iv::TimedEvent const> events) {
    access.push_block(events);
};

using PointEventInput = decltype(
    std::declval<iv::TickSampleContext<EventTickAccessShapeNode> const&>()
        .template input<0>());
using BlockEventInput = decltype(
    std::declval<iv::TickBlockContext<EventTickAccessShapeNode> const&>()
        .template input<0>());
using PointEventOutput = decltype(
    std::declval<iv::TickSampleContext<EventTickAccessShapeNode> const&>()
        .template output<0>());
using BlockEventOutput = decltype(
    std::declval<iv::TickBlockContext<EventTickAccessShapeNode> const&>()
        .template output<0>());

static_assert(!HasEventSubrange<PointEventInput>);
static_assert(HasEventSubrange<BlockEventInput>);
static_assert(HasCurrentEventPush<PointEventOutput>);
static_assert(HasCurrentEventPush<BlockEventOutput>);
static_assert(!HasEventOffsetPush<PointEventOutput>);
static_assert(!HasEventBlockPush<PointEventOutput>);
static_assert(HasEventOffsetPush<BlockEventOutput>);
static_assert(HasEventBlockPush<BlockEventOutput>);

struct MixedAccessIndexNode {
    static constexpr auto inputs()
    {
        return std::tuple{};
    }

    static constexpr auto outputs()
    {
        return std::tuple {
            iv::output<iv::Sample>({"background_sample", "Background sample"}, iv::OutputProduction::coverage),
            iv::output<iv::Sample>({"realtime_sample", "Realtime sample"}, iv::OutputProduction::sequential),
            iv::event_output({"background_event", "Background event"}, iv::EventTypeId::trigger, iv::OutputProduction::coverage),
            iv::event_output({"realtime_event", "Realtime event"}, iv::EventTypeId::trigger, iv::OutputProduction::sequential),
        };
    }
};

template<class Context>
concept ExposesLegacyTockState = requires(Context const& context) {
    context.tock_state();
};

template<class Context>
concept ExposesRealtimeStorage = requires(Context const& ctx) { ctx.storage(); };
template<class Context>
concept ExposesMaxBlockSize = requires(Context const& ctx) { ctx.max_block_size(); };
static_assert(!ExposesRealtimeStorage<iv::InitializationContext<BackgroundSource>>);
static_assert(!ExposesMaxBlockSize<iv::InitializationContext<BackgroundSource>>);
static_assert(std::is_void_v<iv::NodeRealtimeState<BackgroundSource>::Type>);
static_assert(iv::details::node_state_size<BackgroundSource>() == 0);
struct LegacyStateNode { struct TockState {}; };
static_assert(!iv::details::background_state_type_is_valid_v<LegacyStateNode>);

static_assert(std::same_as<iv::NodeBackgroundState<BackgroundSource>::Type,
    BackgroundSource::State>);
static_assert(iv::details::node_background_state_size<BackgroundSource>()
    == sizeof(BackgroundSource::State));
static_assert(iv::details::node_background_state_alignment<BackgroundSource>()
    == alignof(BackgroundSource::State));
static_assert(std::same_as<
    decltype(iv::TickBlockContext<BackgroundSource>::index),
    iv::FractionalGlobalIndex>);
static_assert(iv::details::declares_tock_sample_outputs_v<BackgroundSource>);
static_assert(!iv::details::declares_random_access_inputs_v<BackgroundSource>);
static_assert(iv::details::declares_random_access_inputs_v<BackgroundTransform>);
static_assert(iv::details::declares_tock_outputs_v<BackgroundTransform>);
static_assert(iv::details::declares_random_access_sample_inputs_v<BackgroundTransform>);
static_assert(iv::details::declares_random_access_event_inputs_v<BackgroundTransform>);
static_assert(iv::details::declares_tock_sample_outputs_v<BackgroundTransform>);
static_assert(iv::details::declares_tock_event_outputs_v<BackgroundTransform>);
static_assert(iv::details::background_dsp_node_declaration_is_valid_v<BackgroundSource>);
static_assert(iv::details::background_dsp_node_declaration_is_valid_v<BackgroundTransform>);
static_assert(iv::details::background_dsp_node_declaration_is_valid_v<BackgroundInputOnly>);
static_assert(iv::details::background_dsp_node_declaration_is_valid_v<
    PersistedRealtimeNode>);
static_assert(!iv::details::background_dsp_node_declaration_is_valid_v<MissingBackgroundTock>);
static_assert(!iv::details::background_dsp_node_declaration_is_valid_v<StrayTock>);
static_assert(!iv::details::background_dsp_node_declaration_is_valid_v<StrayForward>);
static_assert(!iv::details::background_dsp_node_declaration_is_valid_v<StrayReverse>);
static_assert(iv::details::static_random_access_input_port_index<
    BackgroundTransform, "samples">() == 0);
static_assert(iv::details::static_random_access_event_input_port_index<
    BackgroundTransform, "events">() == 0);
static_assert(iv::details::static_tock_output_port_index<
    BackgroundTransform, "samples_out">() == 0);
static_assert(iv::details::static_tock_event_output_port_index<
    BackgroundTransform, "events_out">() == 0);
static_assert(iv::details::static_output_port_is_tock<
    BackgroundTransform, "events_out">());
static_assert(iv::details::static_output_port_is_tock<
    MixedAccessIndexNode, "background_event">());
static_assert(!iv::details::static_output_port_is_tock<
    MixedAccessIndexNode, "realtime_event">());
static_assert(iv::details::static_output_port_index<
    MixedAccessIndexNode, "realtime_sample">() == 1);
static_assert(iv::details::static_realtime_output_port_index<
    MixedAccessIndexNode, "realtime_sample">() == 0);
static_assert(iv::details::static_event_output_port_index<
    MixedAccessIndexNode, "realtime_event">() == 1);
static_assert(iv::details::static_realtime_event_output_port_index<
    MixedAccessIndexNode, "realtime_event">() == 0);
static_assert(iv::details::reflected_sample_output_count_v<
    MixedAccessIndexNode> == 1);
static_assert(iv::details::reflected_event_output_count_v<
    MixedAccessIndexNode> == 1);
static_assert(iv::is_buffered(
    iv::port_config_at<0>(PersistedRealtimeNode::outputs())));
static_assert(iv::is_buffered(
    iv::port_config_at<1>(PersistedRealtimeNode::outputs())));
static_assert(!ExposesLegacyTockState<iv::TickBlockContext<BackgroundSource>>);
static_assert(!ExposesLegacyTockState<
    iv::PropagateForwardCoverageContext<BackgroundSource>>);
static_assert(!ExposesLegacyTockState<
    iv::PropagateReverseCoverageContext<BackgroundSource>>);
static_assert(!ExposesLegacyTockState<iv::TockCoverageContext<BackgroundSource>>);
static_assert(requires(iv::TockCoverageContext<BackgroundSource> const& ctx) { ctx.state(); });
static_assert(iv::details::node_compiler_operations<BackgroundSource>()
    .tock_coverage != nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundSource>()
    .tock_coverage_batch != nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundSource>()
    .tick_block == nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundSource>()
    .skip_block == nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundSource>().valid());
static_assert(iv::details::node_compiler_operations<BackgroundSource>()
    .propagate_forward_coverage != nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundSource>()
    .propagate_forward_coverage_batch != nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundSource>()
    .propagate_reverse_coverage == nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundSource>()
    .propagate_reverse_coverage_batch == nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundTransform>()
    .propagate_reverse_coverage != nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundTransform>()
    .propagate_reverse_coverage_batch != nullptr);
static_assert(iv::details::node_compiler_operations<BackgroundInputOnly>()
    .tock_coverage == nullptr);
static_assert(iv::details::node_compiler_operations<PersistedRealtimeNode>()
    .tock_coverage == nullptr);
static_assert(iv::details::node_compiler_operations<PersistedRealtimeNode>()
    .propagate_forward_coverage == nullptr);
static_assert(iv::details::node_compiler_operations<PersistedRealtimeNode>()
    .tick_block_batch != nullptr);
static_assert(iv::details::node_compiler_operations<PersistedRealtimeNode>()
    .skip_block_batch != nullptr);
static_assert(iv::details::node_compiler_operations<PersistedRealtimeNode>().valid());

struct SampleData {
    std::array<iv::Sample, 8> values {
        0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f,
    };
};

struct SampleWrites { std::array<iv::Sample, 8> values {}; };

struct EventData {
    std::array<iv::TimedEvent, 4> events {{
        {.time = index(2), .value = iv::TriggerEvent{}},
        {.time = index(3), .value = iv::TriggerEvent{}},
        {.time = index(10), .value = iv::TriggerEvent{}},
        {.time = index(12), .value = iv::TriggerEvent{}},
    }};
};

void for_each_event(
    void const* data,
    std::size_t,
    iv::GlobalIndexRange selected,
    void* visitor_data,
    iv::RandomAccessEventInputPort::VisitEvent visitor)
{
    for (auto const& event : static_cast<EventData const*>(data)->events) {
        if (selected.contains(event.time)) visitor(visitor_data, event);
    }
}

struct EventWrites { std::vector<iv::TimedEvent> events; };
void write_event(void* data, std::size_t, iv::TimedEvent const& event)
{
    static_cast<EventWrites*>(data)->events.push_back(event);
}

TEST(BackgroundDspPorts, PersistedRealtimeOutputsUseOrdinaryTickBindings)
{
    std::array<iv::Sample, 256> sample_storage {};
    iv::OutputDisposition sample_disposition{};
    std::array sample_outputs{
        sample_output_binding(
            std::span{sample_storage},
            iv::mono_interleaved_channel_layout)};
    sample_outputs[0].sequential_begin_index = 128;
    std::array<iv::TimedEvent, 16> event_storage {};
    iv::EventSharedPortData event_shared {
        event_storage, 0, 0, iv::EventTypeId::trigger,
    };
    iv::OutputDisposition event_disposition{};
    std::array event_outputs {iv::EventOutputPort(
        event_shared,
        iv::EventTypeId::trigger,
        0,
        0,
        nullptr)};

    iv::details::TickRecordingBindings<PersistedRealtimeNode> recording{};
    recording.sample_outputs[0] = &sample_disposition;
    recording.event_outputs[0] = &event_disposition;

    iv::do_tick_block(
        PersistedRealtimeNode{},
        iv::TickBlockContext<PersistedRealtimeNode>{
            iv::TickContext<PersistedRealtimeNode>{
                iv::details::TickPortBindings<PersistedRealtimeNode>{
                    .continuous_outputs = sample_outputs,
                    .event_outputs = event_outputs,
                    .recording = recording,
                },
            },
            iv::FractionalGlobalIndex::from_global(index(128)),
            4,
        });

    EXPECT_FLOAT_EQ(sample_storage[128], 0.0f);
    EXPECT_FLOAT_EQ(sample_storage[129], 1.0f);
    EXPECT_FLOAT_EQ(sample_storage[130], 2.0f);
    EXPECT_FLOAT_EQ(sample_storage[131], 3.0f);
    EXPECT_EQ(sample_disposition, iv::OutputDisposition::written);
    ASSERT_EQ(event_shared.write_index, 1u);
    EXPECT_EQ(event_storage[0].time, index(130));
    EXPECT_EQ(event_disposition, iv::OutputDisposition::written);
}

TEST(BackgroundDspPorts, ReflectedOutputsExposeFinalInvocationDisposition)
{
    std::array<iv::Sample, 8> sample_storage{};
    std::array sample_bindings{
        sample_output_binding(
            std::span{sample_storage},
            iv::mono_interleaved_channel_layout)};
    auto& sample = sample_bindings[0];

    struct EventStorage {
        std::size_t count = 0;
        std::array<iv::TimedEvent, 8> events{};
    } event_storage;
    std::array<iv::ReflectedEventOutputPortBinding, 1> event_bindings{{{
        .storage = {
            .storage = reinterpret_cast<std::byte*>(&event_storage),
            .count_offset = offsetof(EventStorage, count),
            .events_offset = offsetof(EventStorage, events),
            .event_capacity = event_storage.events.size(),
            .type = iv::EventTypeId::trigger,
        },
        .source_type = iv::EventTypeId::trigger,
    }}};
    auto context = iv::ReflectedNodeTickContext{
        .continuous_output_bindings = sample_bindings,
        .event_output_bindings = event_bindings,
    };
    auto const operations =
        iv::details::node_compiler_operations<DispositionNode>();

    sample.disposition = iv::OutputDisposition::written;
    event_bindings[0].disposition = iv::OutputDisposition::written;
    DispositionNode untouched;
    operations.tick_block(&untouched, context, index(0), 4);
    EXPECT_EQ(sample.disposition, iv::OutputDisposition::untouched);
    EXPECT_EQ(event_bindings[0].disposition,
        iv::OutputDisposition::untouched);

    DispositionNode voiding{.void_outputs = true};
    operations.tick_block(&voiding, context, index(4), 4);
    EXPECT_EQ(sample.disposition, iv::OutputDisposition::voided);
    EXPECT_EQ(event_bindings[0].disposition, iv::OutputDisposition::voided);
}

TEST(BackgroundDspPorts, ExplicitEmptyEventBlockIsAnOrdinaryWrite)
{
    struct EventStorage {
        std::size_t count = 0;
        std::array<iv::TimedEvent, 8> events{};
    } storage;
    std::array<iv::ReflectedEventOutputPortBinding, 1> bindings{{{
        .storage = {
            .storage = reinterpret_cast<std::byte*>(&storage),
            .count_offset = offsetof(EventStorage, count),
            .events_offset = offsetof(EventStorage, events),
            .event_capacity = storage.events.size(),
            .type = iv::EventTypeId::trigger,
        },
        .source_type = iv::EventTypeId::trigger,
    }}};
    auto const operations =
        iv::details::node_compiler_operations<EmptyPersistedEventBlockNode>();
    EmptyPersistedEventBlockNode node;

    operations.tick_block(
        &node,
        iv::ReflectedNodeTickContext{.event_output_bindings = bindings},
        index(16),
        4);

    EXPECT_EQ(bindings[0].disposition, iv::OutputDisposition::written);
    EXPECT_EQ(storage.count, 0u);
}

TEST(BackgroundDspPorts, GeneratedPersistedSkipOutputsAreOrdinaryWrites)
{
    std::array<iv::Sample, 8> samples{};
    std::array bindings{
        sample_output_binding(
            std::span{samples},
            iv::mono_interleaved_channel_layout)};
    struct EventStorage {
        std::size_t count = 0;
        std::array<iv::TimedEvent, 8> events{};
    } event_storage;
    std::array<iv::ReflectedEventOutputPortBinding, 1> event_bindings{{{
        .storage = {
            .storage = reinterpret_cast<std::byte*>(&event_storage),
            .count_offset = offsetof(EventStorage, count),
            .events_offset = offsetof(EventStorage, events),
            .event_capacity = event_storage.events.size(),
            .type = iv::EventTypeId::trigger,
        },
        .source_type = iv::EventTypeId::trigger,
    }}};
    auto const operations =
        iv::details::node_compiler_operations<
            DefaultSkippedPersistedNode>();
    DefaultSkippedPersistedNode node;

    operations.skip_block(
        &node,
        iv::ReflectedNodeTickContext{
            .continuous_output_bindings = bindings,
            .event_output_bindings = event_bindings,
        },
        index(0),
        4);

    EXPECT_EQ(bindings[0].disposition, iv::OutputDisposition::written);
    EXPECT_EQ(
        event_bindings[0].disposition, iv::OutputDisposition::written);
    EXPECT_EQ(event_storage.count, 0u);
}

TEST(BackgroundDspPorts, SamplerCopiesStereoAtUnityAndLeavesOutputUntouchedWhenDisarmed)
{
    std::array<iv::Sample, 8> audio{0.25f, -0.4f, 0.5f, -0.3f, -0.6f, 0.1f, -0.7f, 0.8f};
    std::array<iv::Sample, 4> record{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<iv::Sample, 8> recorded{};
    std::array inputs{
        iv::ReflectedContinuousInputPortBinding{
            .storage = stereo_sample_storage_binding(audio), .contiguous_value_capacity = record.size(),
        },
        sample_input_binding(record),
    };
    std::array outputs{iv::ReflectedContinuousOutputPortBinding{.storage = stereo_sample_storage_binding(recorded)}};
    auto const context = iv::ReflectedNodeTickContext{
        .continuous_input_bindings = inputs, .continuous_output_bindings = outputs,
    };
    auto const operations = iv::details::node_compiler_operations<iv::Sampler>();
    iv::Sampler sampler;

    operations.tick_block(&sampler, context, index(0), record.size());
    EXPECT_EQ(outputs[0].disposition, iv::OutputDisposition::written);
    for (std::size_t i = 0; i < audio.size(); ++i) EXPECT_EQ(recorded[i].value, audio[i].value);

    record.fill(iv::Sample{0.0f});
    for (auto callback : {operations.tick_block, operations.skip_block}) {
        recorded.fill(iv::Sample{0.75f});
        callback(&sampler, context, index(4), record.size());
        EXPECT_EQ(outputs[0].disposition, iv::OutputDisposition::untouched);
        for (auto sample : recorded) EXPECT_EQ(sample.value, 0.75f);
    }
}

TEST(TickPointwiseExecution, StereoClipPreservesChannelsAndHasReplayableComputedOutput)
{
    auto const nan = std::numeric_limits<float>::quiet_NaN();
    auto const infinity = std::numeric_limits<float>::infinity();
    std::array<iv::Sample, 8> audio{nan, 0.5f, -2.0f, 2.0f, infinity, -infinity, -0.25f, -nan};
    std::array<iv::Sample, 8> clipped{};
    auto const frames = audio.size() / 2;
    std::array inputs{iv::ReflectedContinuousInputPortBinding{
        .storage = stereo_sample_storage_binding(audio), .contiguous_value_capacity = frames,
    }};
    std::array outputs{iv::ReflectedContinuousOutputPortBinding{.storage = stereo_sample_storage_binding(clipped)}};
    iv::StereoClip clip;
    auto const request = iv::details::make_node_build_request(clip);
    ASSERT_NE(request.compiler_record, nullptr);
    EXPECT_EQ(request.compiler_record->replay_mode, iv::TickReplayMode::enabled);

    auto const operations = iv::details::node_compiler_operations<iv::StereoClip>();
    operations.tick_block(&clip, {
        .continuous_input_bindings = inputs, .continuous_output_bindings = outputs,
    }, index(0), frames);

    std::array<iv::Sample, 8> const expected{0.0f, 0.5f, -1.0f, 1.0f, 1.0f, -1.0f, -0.25f, 0.0f};
    EXPECT_EQ(clipped, expected);
}

TEST(TickPointwiseExecution, SampleToPositionPreservesFractionsAcrossTheIndexSeam)
{
    auto const infinity = std::numeric_limits<float>::infinity();
    auto const nan = std::numeric_limits<float>::quiet_NaN();
    std::array<iv::Sample, 8> samples{12.25f, -0.5f, -12.25f, 0x1p63f, 0x1p64f, 0x1.000002p64f, infinity, nan};
    std::array<iv::FractionalGlobalIndex, samples.size()> positions{};
    auto const geometry = iv::continuous_value_storage_geometry(
        iv::continuous_value_type_id_v<iv::FractionalGlobalIndex>, std::nullopt);
    ASSERT_TRUE(geometry);
    std::array inputs{sample_input_binding(samples)};
    iv::ReflectedContinuousPortStorageBinding storage{
        .geometry = *geometry, .value_capacity = positions.size(),
    };
    storage.channels[0] = {
        .storage = reinterpret_cast<std::byte*>(positions.data()),
        .value_capacity = positions.size(),
        .value_stride_bytes = sizeof(positions[0]),
    };
    std::array outputs{iv::ReflectedContinuousOutputPortBinding{.storage = storage}};
    iv::SampleToPosition node;
    auto const operations = iv::details::node_compiler_operations<iv::SampleToPosition>();
    operations.tick_block(&node, {
        .continuous_input_bindings = inputs, .continuous_output_bindings = outputs,
    }, index(0), samples.size());

    constexpr auto quarter = std::uint64_t{1} << 62;
    using Position = iv::FractionalGlobalIndex;
    std::array const expected{
        Position::from_parts(index(12), quarter),
        Position::from_parts(index(-1), 2 * quarter),
        Position::from_parts(index(-13), 3 * quarter),
        Position::from_global(index(std::numeric_limits<std::int64_t>::min())),
        Position{},
        Position::from_global(index(std::int64_t{1} << 41)),
        Position{},
        Position{},
    };
    EXPECT_EQ(positions, expected);
}

TEST(TickPointwiseExecution, SampleToPositionUsesItsInputCoverageForReplay)
{
    iv::SampleToPosition node;
    auto const request = iv::details::make_node_build_request(node);
    ASSERT_NE(request.compiler_record, nullptr);
    EXPECT_EQ(request.compiler_record->replay_mode, iv::TickReplayMode::enabled);
    auto storage = iv::details::copy_node_config_bytes(
        request.config, request.config_size, request.config_alignment);
    auto const description = iv::details::materialize_node_description(request, std::move(storage));

    ASSERT_EQ(description.tick_output_coverage.size(), 1u);
    auto const& rule = description.tick_output_coverage.front();
    EXPECT_EQ(rule.kind, iv::PortKind::sample);
    EXPECT_EQ(rule.output, 0u);
    EXPECT_EQ(rule.terms, (std::vector{iv::details::TickCoverageTerm{
        .op = iv::details::TickCoverageOp::input, .kind = iv::PortKind::sample, .first = 0,
    }}));
}

TEST(BackgroundDspPorts, EphemeralWritesDoNotObserveOutputDisposition)
{
    std::array<iv::Sample, 8> samples{};
    std::array sample_bindings{
        sample_output_binding(std::span{samples})};
    sample_bindings[0].disposition = iv::OutputDisposition::voided;

    struct EventStorage {
        std::size_t count = 0;
        std::array<iv::TimedEvent, 8> events{};
    } events;
    std::array<iv::ReflectedEventOutputPortBinding, 1> event_bindings{{{
        .storage = {
            .storage = reinterpret_cast<std::byte*>(&events),
            .count_offset = offsetof(EventStorage, count),
            .events_offset = offsetof(EventStorage, events),
            .event_capacity = events.events.size(),
            .type = iv::EventTypeId::trigger,
        },
        .source_type = iv::EventTypeId::trigger,
        .disposition = iv::OutputDisposition::voided,
    }}};
    auto const operations =
        iv::details::node_compiler_operations<EphemeralOutputNode>();
    EphemeralOutputNode node;

    operations.tick_block(
        &node,
        iv::ReflectedNodeTickContext{
            .continuous_output_bindings = sample_bindings,
            .event_output_bindings = event_bindings,
        },
        index(0),
        4);

    EXPECT_EQ(
        sample_bindings[0].disposition, iv::OutputDisposition::voided);
    EXPECT_EQ(
        event_bindings[0].disposition, iv::OutputDisposition::voided);
    EXPECT_FLOAT_EQ(samples[0], 1.0f);
    EXPECT_EQ(events.count, 1u);

    operations.skip_block(
        &node,
        iv::ReflectedNodeTickContext{
            .continuous_output_bindings = sample_bindings,
            .event_output_bindings = event_bindings,
        },
        index(4),
        4);
    EXPECT_EQ(
        sample_bindings[0].disposition, iv::OutputDisposition::voided);
    EXPECT_EQ(
        event_bindings[0].disposition, iv::OutputDisposition::voided);
    EXPECT_EQ(events.count, 0u);
}

// Tick-time Random Access reads only the callback-pinned published or
// materialized view; it never aliases current Tick data and therefore exposes
// no Sequential current-block access.
TEST(BackgroundDspPorts, RandomAccessInputsExposeOnlyTheirPinnedViewsFromTickBlock)
{
    auto const sample_coverage = index_coverage({{0, 8}});
    auto const event_coverage = index_coverage({{0, 4}, {10, 14}});
    std::array const event_regions{range(0, 4), range(10, 14)};
    SampleData sample_data;
    EventData event_data;
    auto const sample_geometry = *iv::continuous_value_storage_geometry(
        iv::continuous_value_type_id_v<iv::Sample>, std::nullopt);
    std::array sample_regions {iv::ContinuousRegionStorageView{
        .storage = reinterpret_cast<std::byte*>(sample_data.values.data()),
        .range = range(0, 8),
        .geometry = sample_geometry,
        .channel_layout = iv::mono_planar_channel_layout,
    }};
    std::array random_access_inputs {iv::RandomAccessContinuousInputPort{
        .regions = sample_regions.data(),
        .region_count = sample_regions.size(),
        .coverage_value = &sample_coverage,
        .geometry = sample_geometry,
    }};
    std::array random_access_event_inputs {iv::RandomAccessEventInputPort{
        .data = &event_data,
        .region_ranges = event_regions.data(),
        .region_count = event_regions.size(),
        .coverage_value = &event_coverage,
        .for_each_event = &for_each_event,
    }};

    iv::TickBlockContext<BackgroundInputOnly> context {
        iv::TickContext<BackgroundInputOnly> {
            iv::details::TickPortBindings<BackgroundInputOnly>{
                .random_access_inputs = random_access_inputs,
                .random_access_event_inputs = random_access_event_inputs,
            },
        },
        iv::FractionalGlobalIndex::from_global(index(8)),
        8,
    };

    auto samples = context.input<0>();
    static_assert(!HasCurrentBlockIndex<decltype(samples)>);
    static_assert(!HasBlock<decltype(samples)>);
    EXPECT_EQ(samples.coverage(), sample_coverage);
    ASSERT_EQ(samples.regions().size(), 1u);
    EXPECT_FLOAT_EQ(
        static_cast<float>(samples.regions()[0].at(index(2))), 2.0f);

    auto events = context.input<1>();
    static_assert(!HasCurrentEvents<decltype(events)>);
    EXPECT_EQ(events.coverage(), event_coverage);
    std::vector<iv::GlobalIndex> arbitrary;
    events.regions()[1].for_each([&](iv::TimedEvent const& event) {
        arbitrary.push_back(event.time);
    });
    EXPECT_EQ(arbitrary,
        (std::vector<iv::GlobalIndex>{index(10), index(12)}));
}

TEST(BackgroundDspPorts, TockContextExposesCoverageAndSampleEventBindings)
{
    auto const input_coverage = index_coverage({{0, 8}});
    auto const event_coverage = index_coverage({{0, 4}, {10, 14}});
    auto const sample_request = index_coverage({{2, 5}});
    auto const event_request = index_coverage({{10, 14}});
    std::array const event_input_regions{range(0, 4), range(10, 14)};
    std::array const event_output_regions{range(10, 14)};
    SampleData sample_data;
    SampleWrites sample_writes;
    EventData event_data;
    EventWrites event_writes;

    auto const sample_geometry = *iv::continuous_value_storage_geometry(
        iv::continuous_value_type_id_v<iv::Sample>, std::nullopt);
    std::array sample_input_regions {iv::ContinuousRegionStorageView{
        .storage = reinterpret_cast<std::byte*>(sample_data.values.data()),
        .range = range(0, 8),
        .geometry = sample_geometry,
        .channel_layout = iv::mono_planar_channel_layout,
    }};
    std::array sample_output_regions {iv::ContinuousRegionStorageView{
        .storage = reinterpret_cast<std::byte*>(sample_writes.values.data()),
        .range = range(2, 5),
        .geometry = sample_geometry,
        .channel_layout = iv::mono_planar_channel_layout,
    }};
    std::array sample_inputs {iv::RandomAccessContinuousInputPort{
        .regions = sample_input_regions.data(),
        .region_count = sample_input_regions.size(),
        .coverage_value = &input_coverage,
        .geometry = sample_geometry,
    }};
    std::array sample_outputs {iv::TockContinuousOutputPort{
        .regions = sample_output_regions.data(),
        .region_count = sample_output_regions.size(),
        .requested_coverage_value = &sample_request,
        .geometry = sample_geometry,
    }};
    std::array event_inputs {iv::RandomAccessEventInputPort{
        .data = &event_data,
        .region_ranges = event_input_regions.data(),
        .region_count = event_input_regions.size(),
        .coverage_value = &event_coverage,
        .for_each_event = &for_each_event,
    }};
    std::array event_outputs {iv::TockEventOutputPort{
        .data = &event_writes,
        .region_ranges = event_output_regions.data(),
        .region_count = event_output_regions.size(),
        .requested_coverage_value = &event_request,
        .write_event = &write_event,
    }};
    iv::TockCoverageContext<BackgroundTransform> context {
        .inputs = sample_inputs,
        .outputs = sample_outputs,
        .event_inputs = event_inputs,
        .event_outputs = event_outputs,
        .sample_rate = 88200,
    };
    BackgroundTransform node;
    iv::do_tock_coverage(node, context);
    EXPECT_EQ(node.tock_sample_rate, 88200u);

    EXPECT_EQ(context.input<"samples">().coverage(), input_coverage);
    auto const input_regions = context.input<"samples">().regions();
    ASSERT_EQ(input_regions.size(), 1u);
    EXPECT_FLOAT_EQ(
        static_cast<float>(input_regions[0].at(index(3))), 3.0f);
    auto output_regions = context.output<"samples_out">().regions();
    ASSERT_EQ(output_regions.size(), 1u);
    output_regions[0].at(index(3)) = 0.75f;
    EXPECT_FLOAT_EQ(static_cast<float>(sample_writes.values[1]), 0.75f);

    std::vector<iv::GlobalIndex> visited;
    context.input<"events">().regions()[1].for_each(
        [&](iv::TimedEvent const& event) {
        visited.push_back(event.time);
    });
    EXPECT_EQ(visited,
        (std::vector<iv::GlobalIndex>{index(10), index(12)}));
    context.output<"events_out">().regions()[0].write(
        {.time = index(12), .value = iv::TriggerEvent{}});
    ASSERT_EQ(event_writes.events.size(), 1u);
    EXPECT_EQ(event_writes.events.front().time, index(12));
}

TEST(BackgroundDspPorts, RegionAccessUsesResolvedFFTBlockGeometry)
{
    auto const geometry = *iv::continuous_value_storage_geometry(
        iv::ContinuousValueTypeId::fft_block, std::size_t{2});
    auto const selected = range(40, 42);
    iv::IndexCoverage const coverage{selected};
    std::array input_values{
        iv::FFTBin{1.0f, 2.0f},
        iv::FFTBin{3.0f, 4.0f},
        iv::FFTBin{5.0f, 6.0f},
        iv::FFTBin{7.0f, 8.0f},
    };
    std::array<iv::FFTBin, 4> output_values{};
    std::array input_regions{iv::ContinuousRegionStorageView{
        .storage = reinterpret_cast<std::byte*>(input_values.data()),
        .range = selected,
        .geometry = geometry,
        .channel_layout = iv::mono_planar_channel_layout,
    }};
    std::array output_regions{iv::ContinuousRegionStorageView{
        .storage = reinterpret_cast<std::byte*>(output_values.data()),
        .range = selected,
        .geometry = geometry,
        .channel_layout = iv::mono_planar_channel_layout,
    }};
    std::array inputs{iv::RandomAccessContinuousInputPort{
        .regions = input_regions.data(),
        .region_count = input_regions.size(),
        .coverage_value = &coverage,
        .geometry = geometry,
    }};
    std::array outputs{iv::TockContinuousOutputPort{
        .regions = output_regions.data(),
        .region_count = output_regions.size(),
        .requested_coverage_value = &coverage,
        .geometry = geometry,
    }};
    iv::TockCoverageContext<BackgroundFFTRegionTransform> context{
        .inputs = inputs,
        .outputs = outputs,
    };

    BackgroundFFTRegionTransform node;
    iv::do_tock_coverage(node, context);
    EXPECT_EQ(output_values, input_values);
}

TEST(BackgroundDspPorts,
     FractionalGlobalIndexRegionAndCoverageExposeTypedContiguousStorage)
{
    auto const geometry = *iv::continuous_value_storage_geometry(
        iv::continuous_value_type_id_v<iv::FractionalGlobalIndex>,
        std::nullopt);
    auto const first_range = range(4, 7);
    auto const second_range = range(10, 12);
    iv::IndexCoverage coverage;
    coverage.include(first_range);
    coverage.include(second_range);

    std::array first_values{
        iv::FractionalGlobalIndex::from_parts(index(40), 1),
        iv::FractionalGlobalIndex::from_parts(index(41), 2),
        iv::FractionalGlobalIndex::from_parts(index(42), 3),
    };
    std::array second_values{
        iv::FractionalGlobalIndex::from_parts(index(100), 4),
        iv::FractionalGlobalIndex::from_parts(index(101), 5),
    };
    std::array regions{
        iv::ContinuousRegionStorageView{
            .storage = reinterpret_cast<std::byte*>(first_values.data()),
            .range = first_range,
            .geometry = geometry,
            .channel_layout = iv::mono_planar_channel_layout,
        },
        iv::ContinuousRegionStorageView{
            .storage = reinterpret_cast<std::byte*>(second_values.data()),
            .range = second_range,
            .geometry = geometry,
            .channel_layout = iv::mono_planar_channel_layout,
        },
    };

    iv::ContinuousCoverage<iv::FractionalGlobalIndex> const readable{
        regions, coverage};
    ASSERT_EQ(readable.size(), 2u);
    EXPECT_EQ(readable.coverage(), coverage);
    EXPECT_EQ(readable[0].at(index(5)), first_values[1]);
    EXPECT_EQ(readable[1].value(1), second_values[1]);
    auto const first_elements = readable[0].elements();
    ASSERT_EQ(first_elements.size(), first_values.size());
    EXPECT_EQ(first_elements.front(), first_values.front());
    EXPECT_EQ(first_elements.back(), first_values.back());

    iv::WritableContinuousCoverage<iv::FractionalGlobalIndex> writable{
        regions, coverage};
    writable[0].at(index(6)) =
        iv::FractionalGlobalIndex::from_parts(index(900), 90);
    auto second_elements = writable[1].channel_elements(0);
    ASSERT_EQ(second_elements.size(), second_values.size());
    second_elements[0] =
        iv::FractionalGlobalIndex::from_parts(index(800), 80);
    EXPECT_EQ(first_values[2],
        iv::FractionalGlobalIndex::from_parts(index(900), 90));
    EXPECT_EQ(second_values[0],
        iv::FractionalGlobalIndex::from_parts(index(800), 80));
}

TEST(BackgroundDspPorts, EmptyContinuousCoverageHasAnEmptyIteratorRange)
{
    iv::IndexCoverage const coverage;
    iv::ContinuousCoverage<iv::Sample> const regions{
        std::span<iv::ContinuousRegionStorageView const>{}, coverage};

    EXPECT_TRUE(regions.empty());
    EXPECT_EQ(regions.size(), 0u);
    EXPECT_EQ(regions.begin(), regions.end());
    EXPECT_EQ(regions.coverage(), coverage);
}

static_assert(std::ranges::forward_range<
    iv::ContinuousCoverage<iv::Sample>>);
static_assert(std::ranges::forward_range<
    iv::WritableContinuousCoverage<iv::Sample>>);
static_assert(std::ranges::forward_range<iv::EventCoverage>);
static_assert(std::ranges::forward_range<iv::WritableEventCoverage>);

struct PublishedCoverage {
    std::vector<iv::GlobalIndexRange> regions;
    iv::IndexCoverage coverage;
    iv::IndexCoverage changed;
};
void publish_regions(
    void* data,
    iv::GlobalIndexRange const* regions,
    std::size_t region_count)
{
    auto& published = *static_cast<PublishedCoverage*>(data);
    published.regions.clear();
    if (region_count != 0) {
        published.regions.assign(regions, regions + region_count);
    }
    published.coverage = {};
    for (auto const region : published.regions) {
        published.coverage.include(region);
    }
}
void publish_changed(void* data, iv::IndexCoverage const& changed)
{
    static_cast<PublishedCoverage*>(data)->changed.include(changed);
}

struct RequiredCoverage { iv::IndexCoverage required; };
void publish_required(void* data, iv::IndexCoverage const& required)
{
    static_cast<RequiredCoverage*>(data)->required.include(required);
}

TEST(BackgroundDspPorts, ForwardAndReverseContextsKeepExactDisjointCoverage)
{
    auto const sample_coverage = index_coverage({{10, 20}, {40, 50}});
    auto const sample_changed = index_coverage({{12, 14}, {45, 47}});
    auto const event_coverage = index_coverage({{100, 120}});
    auto const event_changed = index_coverage({{108, 109}});
    std::array sample_regions {range(10, 20), range(40, 50)};
    std::array event_regions {range(100, 120)};
    PublishedCoverage sample_output;
    PublishedCoverage event_output;
    iv::IndexCoverage const empty_output_coverage;
    std::array input_changes {iv::InputCoverageChange{
        .region_ranges_value = sample_regions.data(),
        .region_range_count = sample_regions.size(),
        .coverage_value = &sample_coverage, .changed_value = &sample_changed,
    }};
    std::array event_input_changes {iv::InputCoverageChange{
        .region_ranges_value = event_regions.data(),
        .region_range_count = event_regions.size(),
        .coverage_value = &event_coverage, .changed_value = &event_changed,
    }};
    std::array output_changes {iv::OutputCoverageChange{
        .data = &sample_output,
        .previous_coverage_value = &empty_output_coverage,
        .publish_regions_value = &publish_regions,
        .publish_changed_value = &publish_changed,
    }};
    std::array event_output_changes {iv::OutputCoverageChange{
        .data = &event_output,
        .previous_coverage_value = &empty_output_coverage,
        .publish_regions_value = &publish_regions,
        .publish_changed_value = &publish_changed,
    }};
    BackgroundTransform node;
    iv::PropagateForwardCoverageContext<BackgroundTransform> forward {
        .inputs = input_changes,
        .outputs = output_changes,
        .event_inputs = event_input_changes,
        .event_outputs = event_output_changes,
        .sample_rate = 44100,
    };
    iv::do_propagate_forward_coverage(node, forward);

    EXPECT_EQ(sample_output.coverage, sample_coverage);
    EXPECT_EQ(sample_output.changed, sample_changed);
    EXPECT_EQ(event_output.coverage, event_coverage);
    EXPECT_EQ(event_output.changed, event_changed);
    EXPECT_EQ(node.forward_sample_rate, 44100u);

    auto const sample_demand = index_coverage({{13, 15}, {42, 44}});
    auto const sample_runs = std::array{iv::SamplePositionRun{index(13), 2}, iv::SamplePositionRun{index(42), 2}};
    iv::SamplePositionsView const sample_positions{.runs = sample_runs};
    auto const event_demand = index_coverage({{110, 112}});
    RequiredCoverage sample_input;
    RequiredCoverage event_input;
    std::array input_requirements {iv::InputCoverageRequirement{
        .data = &sample_input,
        .coverage_value = &sample_coverage,
        .publish_required_value = &publish_required,
        .publish_sample_positions = +[](void* data, iv::SamplePositionsView positions) {
            auto& selected = static_cast<RequiredCoverage*>(data)->required;
            for (auto const run : positions.runs) selected.include({run.first, run.count});
            for (auto const position : positions.individual_positions) selected.include({position, 1});
        },
    }};
    std::array event_input_requirements {iv::InputCoverageRequirement{
        .data = &event_input,
        .coverage_value = &event_coverage,
        .publish_required_value = &publish_required,
    }};
    std::array output_requirements {iv::OutputCoverageRequirement{
        .required_value = &sample_demand,
        .required_sample_positions = &sample_positions,
    }};
    std::array event_output_requirements {iv::OutputCoverageRequirement{
        .required_value = &event_demand,
    }};
    iv::PropagateReverseCoverageContext<BackgroundTransform> reverse {
        .inputs = input_requirements,
        .outputs = output_requirements,
        .event_inputs = event_input_requirements,
        .event_outputs = event_output_requirements,
        .sample_rate = 96000,
    };
    iv::do_propagate_reverse_coverage(node, reverse);

    EXPECT_EQ(sample_input.required, sample_demand);
    EXPECT_EQ(event_input.required, event_demand);
    EXPECT_EQ(node.reverse_sample_rate, 96000u);
}

struct DefaultPropagationNode {
    static constexpr auto inputs()
    {
        return std::array {iv::input<iv::Sample>({"input", "Input"}, iv::InputAccess::coverage)};
    }
    static constexpr auto outputs()
    {
        return std::array {iv::output<iv::Sample>({"output", "Output"}, iv::OutputProduction::coverage)};
    }
    void tock_coverage(iv::TockCoverageContext<DefaultPropagationNode>&) const {}
    void propagate_forward_coverage(
        iv::PropagateForwardCoverageContext<DefaultPropagationNode>& context) const
    {
        auto output = context.output<"output">();
        output.publish(output.previous_regions());
        if (context.local_state_changed
            || !context.input<"input">().changed().empty()) {
            output.change(output.previous_coverage());
        }
    }
};

TEST(BackgroundDspPorts, ExactForwardPropagationRetainsCoverageAndInvalidatesIt)
{
    auto const input_coverage = index_coverage({{10, 20}, {50, 60}});
    auto const input_changed = index_coverage({{12, 13}});
    auto const previous_output = index_coverage({{100, 120}, {200, 220}});
    std::array previous_regions {range(100, 120), range(200, 220)};
    PublishedCoverage captured;
    std::array inputs {iv::InputCoverageChange{
        .coverage_value = &input_coverage,
        .changed_value = &input_changed,
    }};
    std::array outputs {iv::OutputCoverageChange{
        .data = &captured,
        .previous_region_ranges_value = previous_regions.data(),
        .previous_region_range_count = previous_regions.size(),
        .previous_coverage_value = &previous_output,
        .publish_regions_value = &publish_regions,
        .publish_changed_value = &publish_changed,
    }};
    DefaultPropagationNode node;
    iv::PropagateForwardCoverageContext<DefaultPropagationNode> context {
        .inputs = inputs,
        .outputs = outputs,
    };

    iv::do_propagate_forward_coverage(node, context);

    EXPECT_EQ(captured.coverage, previous_output);
    EXPECT_EQ(captured.regions,
        (std::vector<iv::GlobalIndexRange>{
            range(100, 120), range(200, 220)}));
    EXPECT_EQ(captured.changed, previous_output);
}

TEST(BackgroundDspPorts, DefaultReversePropagationRequiresWholeInputCoverage)
{
    auto const input_coverage = index_coverage({{10, 20}, {50, 60}});
    auto const output_demand = index_coverage({{100, 101}});
    RequiredCoverage captured;
    std::array inputs {iv::InputCoverageRequirement{
        .data = &captured,
        .coverage_value = &input_coverage,
        .publish_required_value = &publish_required,
    }};
    std::array outputs {iv::OutputCoverageRequirement{
        .required_value = &output_demand,
    }};
    DefaultPropagationNode node;
    iv::PropagateReverseCoverageContext<DefaultPropagationNode> context {
        .inputs = inputs, .outputs = outputs,
    };

    iv::do_propagate_reverse_coverage(node, context);

    EXPECT_EQ(captured.required, input_coverage);
}

TEST(BackgroundDspPorts, TockOnlyNodeHasNoRealtimeCallback)
{
    alignas(BackgroundSource::State)
        std::array<std::byte, sizeof(BackgroundSource::State)> storage {};
    auto* state = std::construct_at(
        reinterpret_cast<BackgroundSource::State*>(storage.data()));
    BackgroundSource node;
    auto const operations = iv::details::node_compiler_operations<BackgroundSource>();

    ASSERT_EQ(operations.tick_block, nullptr);
    ASSERT_EQ(operations.skip_block, nullptr);
    iv::ReflectedNodeTockCoverageContext tock {
        .background_state_storage = storage,
        .sample_rate = 96000,
    };
    operations.tock_coverage(&node, tock);

    EXPECT_EQ(state->calls, 1);
    EXPECT_EQ(state->sample_rate, 96000u);
    std::destroy_at(state);
}

TEST(BackgroundDspPorts, CompilerRecordAnchorsAllBackgroundOperations)
{
    auto const operations = iv::details::node_compiler_operations<BackgroundTransform>();
    ASSERT_NE(operations.tock_coverage, nullptr);
    ASSERT_NE(operations.tock_coverage_batch, nullptr);
    ASSERT_NE(operations.propagate_forward_coverage, nullptr);
    ASSERT_NE(operations.propagate_forward_coverage_batch, nullptr);
    ASSERT_NE(operations.propagate_reverse_coverage, nullptr);
    ASSERT_NE(operations.propagate_reverse_coverage_batch, nullptr);
}

} // namespace

// The curve is a Tock producer with an authored dependency mapping.
static_assert(iv::details::replay_declaration_is_valid_v<iv::automation::Curve>);
static_assert(iv::details::background_dsp_node_declaration_is_valid_v<iv::automation::Curve>);

TEST(NodeBuildRequest, ComputedCurveRetainsItsTockAndCoverageCallbacks)
{
    iv::automation::Curve curve;
    auto const request = iv::details::make_node_build_request(curve);
    ASSERT_NE(request.compiler_record, nullptr);
    auto const& operations = request.compiler_record->operations;
    EXPECT_TRUE(operations.valid());
    EXPECT_EQ(operations.tick_block, nullptr);
    EXPECT_NE(operations.tock_coverage, nullptr);
    EXPECT_NE(operations.propagate_forward_coverage, nullptr);
    EXPECT_NE(operations.propagate_reverse_coverage, nullptr);
    auto storage = iv::details::copy_node_config_bytes(
        request.config, request.config_size, request.config_alignment);
    auto description = iv::details::materialize_node_description(request, std::move(storage));
    EXPECT_TRUE(description.operations.runtime.has_propagate_forward_coverage);
    EXPECT_TRUE(description.operations.runtime.has_propagate_reverse_coverage);
}

TEST(NodeBuildRequest, EmptyPointSourceHasAnEmptyEventGroupWithZeroCapacity)
{
    iv::automation::PointSource source{{}};
    EXPECT_EQ(source.range(48000), range(0, 1));
    auto const request = iv::details::make_node_build_request(source);
    auto storage = iv::details::copy_node_config_bytes(request.config,
        request.config_size, request.config_alignment);
    auto description = iv::details::materialize_node_description(request, std::move(storage));
    ASSERT_EQ(description.event_outputs().size(), 1u);
    EXPECT_EQ(description.event_outputs()[0].max_event_count, 0u);

}

namespace {
using BeatMark = std::pair<std::int64_t, unsigned>;

std::vector<iv::EventRegionInfo> beat_regions(iv::Beats const& beats, std::size_t sample_rate)
{
    std::vector<iv::EventRegionInfo> regions;
    std::array changes{iv::OutputCoverageChange{
        .data = &regions,
        .publish_event_regions_value = +[](void* data, std::span<iv::EventRegionInfo const> published) {
            static_cast<std::vector<iv::EventRegionInfo>*>(data)->assign(published.begin(), published.end());
        },
    }};
    iv::PropagateForwardCoverageContext<iv::Beats> forward{
        .event_outputs = changes, .sample_rate = sample_rate};
    beats.propagate_forward_coverage(forward);
    return regions;
}

std::vector<BeatMark> render_beats(
    iv::Beats const& beats, std::size_t sample_rate, iv::IndexCoverage const& requested)
{
    std::vector<iv::GlobalIndexRange> regions;
    for (auto const& region : beat_regions(beats, sample_rate)) regions.push_back(region.range);
    std::vector<BeatMark> marks;
    std::array outputs{iv::TockEventOutputPort{
        .data = &marks,
        .region_ranges = regions.data(),
        .region_count = regions.size(),
        .requested_coverage_value = &requested,
        .write_event = +[](void* data, std::size_t, iv::TimedEvent const& event) {
            static_cast<std::vector<BeatMark>*>(data)->emplace_back(
                event.time.signed_value(), std::get<iv::BeatEvent>(event.value).depth);
        },
    }};
    iv::TockCoverageContext<iv::Beats> context{
        .event_outputs = outputs, .sample_rate = sample_rate};
    beats.tock_coverage(context);
    std::ranges::sort(marks);
    return marks;
}

TEST(Beats, EmitsCoarsestDepthForEachPositionInDisjointRequestedWindows)
{
    iv::Beats beats{120, 3, {2, 3}};
    EXPECT_EQ(render_beats(beats, 48000,
                  iv::IndexCoverage{range(-1, 12001), range(24000, 24001), range(72000, 72001)}),
        (std::vector<BeatMark>{{0, 0}, {4000, 3}, {8000, 3}, {12000, 2},
            {24000, 1}, {72000, 0}}));
}

TEST(Beats, RoundsAbsolutePositionsConsistentlyAcrossWindowBoundaries)
{
    iv::Beats beats{120, 3, {2}};
    auto const whole = render_beats(beats, 9, iv::IndexCoverage{range(-8, 10)});
    EXPECT_EQ(whole,
        (std::vector<BeatMark>{{-7, 2}, {-4, 1}, {-2, 2}, {0, 0},
            {2, 2}, {5, 1}, {7, 2}, {9, 1}}));

    auto split = render_beats(beats, 9, iv::IndexCoverage{range(-8, -2)});
    for (auto const window : {range(-2, 5), range(5, 10)}) {
        auto const part = render_beats(beats, 9, iv::IndexCoverage{window});
        split.insert(split.end(), part.begin(), part.end());
    }
    EXPECT_EQ(split, whole);
}

TEST(Beats, HandlesRequestsAcrossTheSignedTimelineSeam)
{
    constexpr auto min = std::numeric_limits<std::int64_t>::min();
    constexpr auto max = std::numeric_limits<std::int64_t>::max();
    iv::Beats beats{60, 3, {}};
    EXPECT_EQ(render_beats(beats, 1, iv::IndexCoverage{iv::GlobalIndexRange{index(max - 1), 4}}),
        (std::vector<BeatMark>{{min, 1}, {min + 1, 1}, {max - 1, 0}, {max, 1}}));
}

TEST(Beats, RejectsInvalidTempoMeterAndSubdivisionDensity)
{
    EXPECT_THROW((iv::Beats{std::numeric_limits<double>::quiet_NaN()}), std::invalid_argument);
    EXPECT_THROW((iv::Beats{120, 0}), std::invalid_argument);
    EXPECT_THROW((iv::Beats{120, 4, {1}}), std::invalid_argument);
    EXPECT_THROW((iv::Beats{120, 4, {32, 64}}), std::invalid_argument);
    EXPECT_THROW(render_beats(iv::Beats{}, 7, iv::IndexCoverage{range(0, 20)}),
        std::invalid_argument);
}

TEST(Beats, ComputesSelectedIndicesOfOneSubdivisionWithoutPositionalDemand)
{
    iv::Beats beats{120, 4, {2, 2}};
    auto const regions = beat_regions(beats, 48000);
    auto const selected = std::ranges::find_if(regions, [](auto const& region) {
        return region.range.begin == index(0)
            && std::get<iv::BeatEvent>(*region.index->constant_value).depth == 2;
    });
    ASSERT_NE(selected, regions.end());
    iv::IndexRun const demand{0, 3, 4};
    EXPECT_TRUE(demand.fits(selected->index->event_count));
    std::array<iv::TimedEvent, 3> events{};
    std::array<std::uint8_t, 3> written{};
    std::array selected_runs{iv::EventRunStorageView{
        .region = iv::details::RegionRefAccess::make(1, 0, 0),
        .range = selected->range, .run = demand, .slots = events, .written = written,
        .constant_value = &*selected->index->constant_value, .type = iv::EventTypeId::beat}};
    iv::IndexCoverage const empty;
    std::array outputs{iv::TockEventOutputPort{.requested_coverage_value = &empty, .event_runs = selected_runs}};
    iv::TockCoverageContext<iv::Beats> context{.event_outputs = outputs, .sample_rate = 48000};
    beats.tock_coverage(context);
    EXPECT_EQ(written, (std::array<std::uint8_t, 3>{1, 1, 1}));
    EXPECT_EQ(events[0].time, index(12000));
    EXPECT_EQ(events[1].time, index(108000));
    EXPECT_EQ(events[2].time, index(204000));
    for (auto const& event : events) EXPECT_EQ(std::get<iv::BeatEvent>(event.value).depth, 2);
}

// Computes one demanded curve window. The point input has one logical Region, clip,
// whose events are sorted relative to clip.begin.
std::array<float, 8> compute_curve(
    std::vector<iv::TimedEvent> const& events, iv::GlobalIndexRange clip, iv::GlobalIndex begin,
    std::size_t frames = 8, std::uint64_t step = 1)
{
    struct Points {
        std::vector<iv::TimedEvent> const* events;
        iv::GlobalIndex origin;
    } const points{&events, clip.begin};
    auto const coverage = clip.empty() ? iv::IndexCoverage{} : iv::IndexCoverage{clip};
    std::array<iv::Sample, 8> samples{};
    iv::SamplePositionRun const run{begin, frames, step};
    iv::GlobalIndexRange const window{begin, (frames - 1) * step + 1};
    iv::IndexCoverage requested;
    for (std::size_t slot = 0; slot < frames; ++slot) requested.include({run.position(slot), 1});
    iv::ContinuousRegionStorageView descriptor{
        .storage = reinterpret_cast<std::byte*>(samples.data()), .range = window,
        .geometry = *iv::continuous_value_storage_geometry(
            iv::continuous_value_type_id_v<iv::Sample>, std::nullopt),
        .channel_layout = iv::mono_planar_channel_layout,
        .sample_positions = step == 1 ? std::nullopt : std::optional{run}};
    std::array outputs{iv::TockContinuousOutputPort{
        .regions = &descriptor, .region_count = 1, .requested_coverage_value = &requested,
        .geometry = descriptor.geometry}};
    std::array inputs{iv::RandomAccessEventInputPort{
        .data = &points, .region_ranges = &clip, .region_count = clip.empty() ? 0u : 1u,
        .coverage_value = &coverage,
        .for_each_event = +[](void const*, std::size_t, iv::GlobalIndexRange,
                             void*, iv::RandomAccessEventInputPort::VisitEvent) {},
        .find_neighbors = +[](void const* data, std::size_t, iv::GlobalIndex position,
                              iv::EventNeighborMode mode) {
            auto const& selected = *static_cast<Points const*>(data);
            return iv::sorted_event_neighbors(*selected.events, selected.origin, position, mode);
        },
    }};
    iv::automation::Curve curve;
    auto const operations = iv::details::node_compiler_operations<iv::automation::Curve>();
    iv::IndexCoverage const empty_bound{};
    std::array<iv::RandomAccessContinuousInputPort, 2> const bounds{{
        {.coverage_value = &empty_bound, .geometry = descriptor.geometry},
        {.coverage_value = &empty_bound, .geometry = descriptor.geometry},
    }};
    operations.tock_coverage(&curve, iv::ReflectedNodeTockCoverageContext{
        .inputs = bounds, .outputs = outputs, .event_inputs = inputs,
    });
    std::array<float, 8> values{};
    for (std::size_t i = 0; i < samples.size(); ++i) values[i] = static_cast<float>(samples[i]);
    return values;
}
} // namespace

TEST(NodeBuildRequest, CurveInterpolatesNeighborsAndHoldsTheLastPointTowardTheDistantFirst)
{
    std::vector<iv::TimedEvent> const events{
        {.time = index(0), .value = iv::CurvePointEvent{iv::Sample{0}, iv::CurveInterpolation::bezier, 0}},
        {.time = index(2), .value = iv::CurvePointEvent{iv::Sample{2}, iv::CurveInterpolation::bezier, 0}},
        {.time = index(2), .value = iv::CurvePointEvent{iv::Sample{3}, iv::CurveInterpolation::bezier, 0}},
        {.time = index(4), .value = iv::CurvePointEvent{iv::Sample{5}, iv::CurveInterpolation::bezier, 0}},
    };
    // After the last point the curve heads back to the first point across
    // the rest of the cycle, so nearby samples stay at the last value.
    std::array<float, 8> const expected{0, 1, 3, 4, 5, 5, 5, 5};
    auto const values = compute_curve(events, range(0, 5), index(0));
    for (std::size_t i = 0; i < values.size(); ++i) EXPECT_FLOAT_EQ(values[i], expected[i]) << i;

}

TEST(NodeBuildRequest, CurveRefreshesItsSegmentWhenAStridedRunSkipsAControlPoint)
{
    std::vector<iv::TimedEvent> const points{
        {.time = index(0), .value = iv::CurvePointEvent{iv::Sample{1}, iv::CurveInterpolation::hold, 0}},
        {.time = index(2), .value = iv::CurvePointEvent{iv::Sample{4}, iv::CurveInterpolation::hold, 0}},
        {.time = index(5), .value = iv::CurvePointEvent{iv::Sample{7}, iv::CurveInterpolation::hold, 0}},
    };
    auto const values = compute_curve(points, range(0, 6), index(0), 3, 3);
    EXPECT_FLOAT_EQ(values[0], 1);
    EXPECT_FLOAT_EQ(values[1], 4);
    EXPECT_FLOAT_EQ(values[2], 7);
}

TEST(NodeBuildRequest, CurveInterpolatesTheLastPointWithTheFirstAcrossTheWrap)
{
    // The largest gap lies between index 0 and the last point, so the logical
    // Region begins at 0 and the four-sample gap closes the cycle.
    auto const last = iv::GlobalIndex::from_bits(0).retreated_by(4);
    std::vector<iv::TimedEvent> const events{
        {.time = index(0), .value = iv::CurvePointEvent{iv::Sample{0}, iv::CurveInterpolation::bezier, 0}},
        {.time = last, .value = iv::CurvePointEvent{iv::Sample{4}, iv::CurveInterpolation::bezier, 0}},
    };
    // After index 0 the curve rises toward 4 across almost the whole cycle,
    // so those samples are only approximately 0.
    std::array<float, 8> const expected{4, 3, 2, 1, 0, 0, 0, 0};
    auto const values = compute_curve(events,
        iv::GlobalIndexRange::from_begin_and_end(index(0), last.advanced_by(1)), last);
    for (std::size_t i = 0; i < values.size(); ++i) EXPECT_NEAR(values[i], expected[i], 1e-6f) << i;

    // One point is constant over the whole cycle.
    std::vector<iv::TimedEvent> const single{{.time = index(7), .value = iv::CurvePointEvent{iv::Sample{.25f}, iv::CurveInterpolation::bezier, 0}}};
    for (auto value : compute_curve(single, {index(7), 1}, index(0))) EXPECT_FLOAT_EQ(value, .25f);
}

TEST(NodeBuildRequest, CurveCoveragePreservesEmptySegmentsAndEqualTimeOutgoingPolicy)
{
    using iv::CurveInterpolation;
    auto point = [](std::int64_t time, float value, CurveInterpolation mode) {
        return iv::TimedEvent{.time = index(time), .value = iv::CurvePointEvent{iv::Sample{value}, mode, 1}};
    };
    using Curve = iv::automation::Curve;
    constexpr auto half = std::uint64_t{1} << 63;
    iv::IndexCoverage const full{{iv::GlobalIndex::from_bits(0), half}, {iv::GlobalIndex::from_bits(half), half}};
    EXPECT_TRUE(Curve::point_coverage({}).empty());
    std::vector points{point(7, .25f, CurveInterpolation::empty)};
    EXPECT_TRUE(Curve::point_coverage(points).empty());
    points[0].value = iv::CurvePointEvent{iv::Sample{.25f}, CurveInterpolation::hold, 1};
    EXPECT_EQ(Curve::point_coverage(points), full);
    points = {point(0, 0, CurveInterpolation::bezier), point(4, 1, CurveInterpolation::empty),
        point(4, 3, CurveInterpolation::hold), point(6, 5, CurveInterpolation::empty)};
    EXPECT_EQ(Curve::point_coverage(points), iv::IndexCoverage{range(0, 6)});
    auto values = compute_curve(points, range(0, 7), index(0), 6);
    EXPECT_FLOAT_EQ(values[4], 3);
    EXPECT_FLOAT_EQ(values[5], 3);
    // A zero-duration intermediate policy cannot add or remove positions.
    points[2].value = iv::CurvePointEvent{iv::Sample{3}, CurveInterpolation::empty, 1};
    EXPECT_EQ(Curve::point_coverage(points), iv::IndexCoverage{range(0, 4)});
    points = {point(9, 1, CurveInterpolation::hold), point(9, 2, CurveInterpolation::empty)};
    EXPECT_TRUE(Curve::point_coverage(points).empty());
    points.back().value = iv::CurvePointEvent{iv::Sample{2}, CurveInterpolation::bezier, 1};
    EXPECT_EQ(Curve::point_coverage(points), full);
    auto constant = compute_curve(points, range(9, 10), index(20));
    for (auto value : constant) EXPECT_FLOAT_EQ(value, 2);
}

TEST(NodeBuildRequest, AutomaticCurveUsesIrregularSpacingAndClampedTangents)
{
    std::vector<iv::TimedEvent> points{
        {.time = index(0), .value = iv::CurvePointEvent{iv::Sample{0}, iv::CurveInterpolation::bezier, 1}},
        {.time = index(4), .value = iv::CurvePointEvent{iv::Sample{1}, iv::CurveInterpolation::bezier, 1}},
        {.time = index(12), .value = iv::CurvePointEvent{iv::Sample{2}, iv::CurveInterpolation::empty, 1}},
    };
    auto automatic = compute_curve(points, range(0, 13), index(0));
    // Shared with the frontend's numerical regression. The weighted harmonic
    // derivative at index 4 is 36/208, rather than an equal-spacing estimate.
    EXPECT_NEAR(automatic[2], .41346153846153844, 1e-6);
    EXPECT_FLOAT_EQ(automatic[4], 1);
    for (std::size_t i = 1; i < automatic.size(); ++i) {
        EXPECT_GE(automatic[i], automatic[i - 1]);
        EXPECT_LE(automatic[i], 2);
    }
    for (auto& point : points) std::get<iv::CurvePointEvent>(point.value).tension = 0;
    auto linear = compute_curve(points, range(0, 13), index(0));
    EXPECT_FLOAT_EQ(linear[2], .5f);
    EXPECT_FLOAT_EQ(linear[6], 1.25f);
    EXPECT_THROW(iv::EventConversionRegistry::plan(iv::EventTypeId::curve_point, iv::EventTypeId::sample), std::logic_error);
}


struct ReplayWithCompleteBufferInput {
    static constexpr iv::TickReplayMode replay_mode = iv::TickReplayMode::enabled;
    static constexpr auto inputs() {
        return std::array{iv::event_input({"points", "Points"}, iv::EventTypeId::sample, iv::InputAccess::region, iv::InputContentAccess::complete_buffer)};
    }
    static constexpr auto outputs() { return std::array{iv::output<iv::Sample>({"value", "Value"})}; }
    void tick_block(iv::TickBlockContext<ReplayWithCompleteBufferInput> const&) const {}
};
static_assert(iv::details::replay_declaration_is_valid_v<ReplayWithCompleteBufferInput>);

TEST(NodeBuildRequest, AutomationRejectsInvalidConstructionData)
{
    EXPECT_THROW((iv::automation::AutomationCurve{{{1, 0, 0}, {1, 1, 1}}}), std::invalid_argument);
    EXPECT_THROW((iv::automation::AutomationCurve{{{1, std::numeric_limits<double>::infinity(), 0}}}),
        std::invalid_argument);
    EXPECT_THROW((iv::automation::AutomationCurve{{{1, 0, std::numeric_limits<float>::quiet_NaN()}}}), std::invalid_argument);
    // Time is cyclic: negative seconds and unsorted lists are valid construction data.
    EXPECT_NO_THROW((iv::automation::AutomationCurve{{{2, 3, 0}, {1, -2, 1}}}));
    // Seconds whose rounded frame leaves the signed timeline view are rejected.
    EXPECT_THROW((void)iv::automation::point_index(0x1p63, 1), std::length_error);
    EXPECT_EQ(iv::automation::point_index(-0x1p63, 1), index(std::numeric_limits<std::int64_t>::min()));
    EXPECT_EQ(iv::automation::point_index(-1, 48000), index(-48000));
}
