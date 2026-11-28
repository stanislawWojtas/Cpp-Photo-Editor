#include "rawdev/engine/invalidation_signal.hpp"

#include <memory>
#include <utility>

#include <boost/signals2/signal.hpp>

namespace rawdev::engine {

struct InvalidationSignal::Impl {
  boost::signals2::signal<void(int)> signal;
};

InvalidationSignal::InvalidationSignal() : impl_{std::make_unique<Impl>()} {}

InvalidationSignal::~InvalidationSignal() = default;

void InvalidationSignal::connect(Slot slot) {
  impl_->signal.connect(std::move(slot));
}

void InvalidationSignal::emit(int first_stage) {
  impl_->signal(first_stage);
}

}  // namespace rawdev::engine
