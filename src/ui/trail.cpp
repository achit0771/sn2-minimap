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

bool TrailBuffer::add(double xCm, double yCm, uint64_t nowMs, double sampleMetres) {
    if (count_ > 0) {
        const TrailPoint& last = at(count_ - 1);
        const double dx = xCm - last.xCm;
        const double dy = yCm - last.yCm;
        // Squared comparison, so no sqrt on the hot path. A sampleMetres of zero
        // or less accepts every frame, which is what a player asking for "no
        // thinning" gets - the config clamps it to a positive minimum rather
        // than relying on this.
        if (sampleMetres > 0.0 && dx * dx + dy * dy < sampleMetres * sampleMetres) {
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

void TrailBuffer::prune(uint64_t nowMs, uint64_t windowMs) {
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
}

void TrailBuffer::clear() {
    head_ = 0;
    count_ = 0;
}

void TrailStore::tick(double xCm, double yCm, uint64_t nowMs, double windowMs,
                      double sampleMetres) {
    if (haveLast_) {
        // kTeleportMetres is metres and the positions are centimetres, so the
        // threshold has to be converted here. Comparing a metre constant against
        // a centimetre delta makes every 5 m of ordinary swimming look like a
        // load - caught by the unit test, not by playing.
        const double dx = xCm - lastXCm_;
        const double dy = yCm - lastYCm_;
        const double limitCm = kTeleportMetres * 100.0;
        if (dx * dx + dy * dy > limitCm * limitCm) {
            reset();
        }
    }
    lastXCm_ = xCm;
    lastYCm_ = yCm;
    haveLast_ = true;

    seq_.fetch_add(1, std::memory_order_acquire);  // odd: writing
    if (buffer_.add(xCm, yCm, nowMs, sampleMetres)) {
        ++adds_;
    }
    buffer_.prune(nowMs, static_cast<uint64_t>(windowMs > 0.0 ? windowMs : 0.0));
    seq_.fetch_add(1, std::memory_order_release);  // even: settled
}

TrailSnapshot TrailStore::snapshot() const {
    TrailSnapshot out;
    // Four attempts is generous: the writer holds the odd value for a few
    // hundred nanoseconds, and a missed attempt only means the trail is one
    // frame older than it could have been.
    for (int attempt = 0; attempt < 4; ++attempt) {
        const uint64_t before = seq_.load(std::memory_order_acquire);
        if ((before & 1u) != 0u) {
            continue;
        }
        out.count = buffer_.count();
        for (int i = 0; i < out.count; ++i) {
            out.points[i] = buffer_.at(i);
        }
        out.sequence = adds_;
        const uint64_t after = seq_.load(std::memory_order_acquire);
        if (before == after) {
            return out;
        }
    }
    // Could not get a clean read. Return what we have rather than nothing: a
    // slightly stale trail is still a usable line, and an empty one would blink
    // the whole layer off on a busy frame.
    return out;
}

void TrailStore::reset() {
    seq_.fetch_add(1, std::memory_order_acquire);
    buffer_.clear();
    haveLast_ = false;
    seq_.fetch_add(1, std::memory_order_release);
}

}  // namespace sn2mm
