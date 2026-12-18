#define ANKERL_NANOBENCH_IMPLEMENT
#include "Budget.hpp"

#include <utility>

namespace illusion::bench
{

std::vector<Benchmark>& registry()
{
    static std::vector<Benchmark> benchmarks;
    return benchmarks;
}

namespace
{

std::vector<std::string>& failures()
{
    static std::vector<std::string> recorded;
    return recorded;
}

} // namespace

void fail(std::string message)
{
    failures().push_back(std::move(message));
}

std::vector<std::string> takeFailures()
{
    return std::exchange(failures(), {});
}

Registrar::Registrar(std::string name, double budgetNs, std::function<void(ankerl::nanobench::Bench&)> run)
{
    registry().push_back(Benchmark{std::move(name), budgetNs, std::move(run)});
}

} // namespace illusion::bench
