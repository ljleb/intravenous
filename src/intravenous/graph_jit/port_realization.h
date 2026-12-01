#pragma once

#include <intravenous/continuous_value.h>
#include <intravenous/graph/port_ids.h>
#include <intravenous/node/port_constraints.h>

#include <compare>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace iv {
struct ConfiguredGraph;
}

namespace iv::graph_jit {

namespace detail {
class PortRealizationSolver;
}

struct ResolvedContinuousPortRealization {
    ContinuousValueTypeId value_type = continuous_value_type_id_v<Sample>;
    std::optional<std::size_t> size {};
    // Number of audio-basis samples represented by one value. Scalar-only
    // coordinate values have no audio sample support.
    std::optional<std::size_t> sample_support {};
    // Authored transported values per logical step of the owning node.
    PortPace local_pace {};
    // Transported values per canonical project sample after graph-wide pace
    // relations have been solved.
    PortPace absolute_pace {};
    std::size_t history = 0;
    std::size_t latency = 0;
    std::size_t preparation_lead = 0;
    CoverageOrdering ordering = CoverageOrdering::unspecified;

private:
    constexpr auto contract() const
    {
        return std::tuple{value_type, size, sample_support,
            local_pace.exponent(), absolute_pace.exponent(), history,
            latency, preparation_lead, ordering};
    }

public:
    constexpr auto operator<=>(
        ResolvedContinuousPortRealization const& other) const
    {
        return contract() <=> other.contract();
    }

    constexpr bool operator==(ResolvedContinuousPortRealization const& other)
        const
    {
        return contract() == other.contract();
    }
};

struct ResolvedEventPortRealization {
    std::size_t history = 0;
    std::size_t latency = 0;
    CoverageOrdering ordering = CoverageOrdering::unspecified;

    constexpr auto operator<=>(
        ResolvedEventPortRealization const&) const = default;
};

struct ResolvedContinuousWireConversion {
    std::size_t connection_index;
    ContinuousValueTypeId source;
    ContinuousValueTypeId target;
};

class ResolvedPortRealization {
    struct Bundle {
        std::vector<ResolvedContinuousPortRealization> inputs {};
        std::vector<ResolvedContinuousPortRealization> outputs {};
        std::vector<ResolvedEventPortRealization> event_inputs {};
        std::vector<ResolvedEventPortRealization> event_outputs {};
        PortPace execution_rate {};
    };

    std::vector<Bundle> bundles_ {};

    explicit ResolvedPortRealization(std::vector<Bundle> bundles)
        : bundles_(std::move(bundles))
    {}

    friend std::expected<ResolvedPortRealization, std::string>
        resolve_port_realization(ConfiguredGraph const&, std::size_t);
    friend class detail::PortRealizationSolver;

public:
    ResolvedPortRealization() = default;

    [[nodiscard]] std::size_t bundle_count() const noexcept
    {
        return bundles_.size();
    }

    [[nodiscard]] ResolvedContinuousPortRealization const& input(
        NodeBundleHandle bundle,
        std::size_t port) const;

    [[nodiscard]] ResolvedContinuousPortRealization const& output(
        NodeBundleHandle bundle,
        std::size_t port) const;

    [[nodiscard]] ResolvedEventPortRealization const& event_input(
        NodeBundleHandle bundle,
        std::size_t port) const;

    [[nodiscard]] ResolvedEventPortRealization const& event_output(
        NodeBundleHandle bundle,
        std::size_t port) const;

    [[nodiscard]] PortPace execution_rate(NodeBundleHandle bundle) const;

    // Lexicographic order of the full resolved callback port contract.
    [[nodiscard]] std::strong_ordering compare_callback_contracts(
        NodeBundleHandle left, NodeBundleHandle right) const;
};

struct ResolvedGraphPorts {
    ResolvedPortRealization ports;
    std::vector<ResolvedContinuousWireConversion> wire_conversions;
};

[[nodiscard]] std::expected<ResolvedGraphPorts, std::string>
resolve_graph_ports(ConfiguredGraph const& graph, std::size_t kernel_block_size);

// Omit the kernel block size when only port geometry is needed. Automatic
// preparation timing is resolved only for a selected execution schedule.
[[nodiscard]] std::expected<ResolvedPortRealization, std::string>
resolve_port_realization(ConfiguredGraph const& graph, std::size_t kernel_block_size = 0);

} // namespace iv::graph_jit
