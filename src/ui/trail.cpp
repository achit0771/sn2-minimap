#include "ui/trail.h"

namespace sn2mm {

const TrailPoint& TrailBuffer::at(int i) const {
    int index = i;
    if (index < 0) {
        index = 0;
    }
    if (index >= count_) {
        index = count_ - 1;
    }
    if (index < 0) {
        index = 0;
    }
    return points_[(head_ + index) % kMaxTrailPoints];
}

bool TrailBuffer::add(double xCm, double yCm, uint64_t nowMs, double sampleCm) {
    if (count_ > 0) {
        const TrailPoint& last = at(count_ - 1);
        const double dx = xCm - last.xCm;
        const double dy = yCm - last.yCm;
        // Compare squared distances. A zero interval accepts every sample.
        if (sampleCm > 0.0 && dx * dx + dy * dy < sampleCm * sampleCm) {
            return false;
        }
    }

    if (count_ == kMaxTrailPoints) {
        // Full: overwrite the oldest. head_ moves with it so at(0) stays the
        // oldest surviving point rather than the slot that was just reused.
        points_[head_] = TrailPoint{xCm, yCm, nowMs};
        head_ = (head_ + 1) % kMaxTrailPoints;
        return true;
    }
    points_[(head_ + count_) % kMaxTrailPoints] = TrailPoint{xCm, yCm, nowMs};
    ++count_;
    return true;
}

bool TrailBuffer::prune(uint64_t nowMs, uint64_t windowMs) {
    const int before = count_;
    if (windowMs == 0) {
        clear();
        return before != 0;
    }
    while (count_ > 0) {
        const TrailPoint& oldest = at(0);
        // nowMs < oldest.ms would be a clock that went backwards; treat it as
        // "not old yet" rather than underflowing into a huge unsigned age and
        // wiping the whole trail.
        if (nowMs >= oldest.ms && nowMs - oldest.ms > windowMs) {
            head_ = (head_ + 1) % kMaxTrailPoints;
            --count_;
            continue;
        }
        break;
    }
    return count_ != before;
}

void TrailBuffer::clear() {
    head_ = 0;
    count_ = 0;
}

void TrailStore::tick(double xCm, double yCm, uint64_t nowMs, double windowMs,
                      double sampleCm) {
    std::lock_guard lock(mutex_);
    const auto window = static_cast<uint64_t>(windowMs > 0.0 ? windowMs : 0.0);
    if (window == 0) {
        if (clearLocked()) revision_.fetch_add(1, std::memory_order_release);
        return;
    }

    if (haveLast_) {
        // kTeleportMetres is metres and the positions are centimetres, so the
        // threshold has to be converted here. Comparing a metre constant against
        // a centimetre delta makes every 5 m of ordinary swimming look like a
        // load - caught by the unit test, not by playing.
        const double dx = xCm - lastXCm_;
        const double dy = yCm - lastYCm_;
        const double limitCm = kTeleportMetres * 100.0;
        if (dx * dx + dy * dy > limitCm * limitCm) {
            clearLocked();
        }
    }
    lastXCm_ = xCm;
    lastYCm_ = yCm;
    haveLast_ = true;

    const bool added = buffer_.add(xCm, yCm, nowMs, sampleCm);
    const bool pruned = buffer_.prune(nowMs, window);
    if (added || pruned) {
        revision_.fetch_add(1, std::memory_order_release);
    }
}

bool TrailStore::updateSnapshot(TrailSnapshot& view) const {
    if (revision_.load(std::memory_order_acquire) == view.revision_) {
        return false;
    }

    std::lock_guard lock(mutex_);
    view.count = buffer_.count();
    for (int i = 0; i < view.count; ++i) {
        const TrailPoint& point = buffer_.at(i);
        view.points[i] = {point.xCm, point.yCm};
    }
    view.revision_ = revision_.load(std::memory_order_relaxed);
    return true;
}

bool TrailStore::clearLocked() {
    const bool hadPoints = buffer_.count() != 0;
    buffer_.clear();
    haveLast_ = false;
    return hadPoints;
}

void TrailStore::setWorld(const void* world) {
    if (world_ == world) return;
    world_ = world;
    std::lock_guard lock(mutex_);
    if (clearLocked()) revision_.fetch_add(1, std::memory_order_release);
}

}  // namespace sn2mm
