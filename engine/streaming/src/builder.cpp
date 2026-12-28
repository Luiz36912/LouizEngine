#include <engine/streaming/builder.h>

#include <engine/scene/scene.h>

#include <exception>
#include <format>
#include <mutex>
#include <utility>

namespace eng {

PartBuilder::PartBuilder(const Registry& registry, const std::map<std::string, std::string>& scenes, const ObjectLibrary& objects, Options options)
    : registry_(registry), scenes_(scenes), objects_(objects), options_(std::move(options)) {}

PartBuilder::~PartBuilder() {
    {
        const std::scoped_lock lock(mutex_);
        stop_ = true;
    }
    wake_.notify_one();
    if (thread_.joinable()) thread_.join();
}

void PartBuilder::request(Job job) {
    {
        const std::scoped_lock lock(mutex_);
        jobs_.push_back(std::move(job));
    }
    if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    wake_.notify_one();
}

std::vector<PartBuilder::Built> PartBuilder::take() {
    const std::scoped_lock lock(mutex_);
    return std::exchange(built_, {});
}

void PartBuilder::forget() {
    const std::scoped_lock lock(mutex_);
    jobs_.clear();
    built_.clear();
    ++round_;
}

PartBuilder::Built PartBuilder::build(const Job& job) const {
    Built built{.part = job.part, .serial = job.serial, .world = {}, .fresh = {}, .error = {}};
    try {
        Scene scene = loadPart(registry_, scenes_.at(job.plan.file), objects_, job.plan.place, job.plan.firstId);
        if (options_.prepare) options_.prepare(scene.world);
        if (options_.describe) scene.world.eachEntity([&](Entity entity) { built.fresh.push_back(saveEntity(registry_, scene.world, entity)); });
        built.world = std::move(scene.world);
    } catch (const std::exception& error) {
        built.error = std::format("scenes/{}: {}", job.plan.file, error.what());
    }
    return built;
}

void PartBuilder::run() {
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [&] { return stop_ || !jobs_.empty(); });
        if (stop_) return;
        const Job job = std::move(jobs_.front());
        jobs_.pop_front();
        const uint32_t round = round_;
        lock.unlock();
        Built built = build(job);
        lock.lock();
        if (round == round_) built_.push_back(std::move(built));
    }
}

} // namespace eng
