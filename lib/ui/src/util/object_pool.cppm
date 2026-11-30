module;

#include <vector>
#include <memory>
#include <utility>
#include <assert.h>

export module tk.object_pool;

import tk.base;
import tk.error_handling;
import tk.hash;

export namespace tk {

template <typename T, uint16 BlockCapacity, typename HandleTag = T>
class ObjectPool;

template <typename Tag>
class [[nodiscard]] ObjectPoolHandle
{
  template <typename, uint16, typename>
  friend class ObjectPool;
  friend struct std::hash<ObjectPoolHandle>;

public:
  constexpr ObjectPoolHandle() noexcept = default;

  constexpr auto valid() const noexcept { return _generation != 0; }

  constexpr explicit operator bool() const noexcept { return valid(); }

  constexpr bool operator==(ObjectPoolHandle const&) const noexcept = default;

private:
  constexpr ObjectPoolHandle(uint16 block_idx, uint16 slot_idx, uint generation) noexcept
    : _block_idx(block_idx), _slot_idx(slot_idx), _generation(generation) {}

  constexpr auto pack() const noexcept
  {
    return static_cast<uint64>(_generation) << 32 |
           static_cast<uint64>(_slot_idx)   << 16 |
           static_cast<uint64>(_block_idx);
  }

private:
  uint16 _block_idx{};
  uint16 _slot_idx{};
  uint   _generation{};
};

template <typename T, uint16 BlockCapacity = 32, typename HandleTag = T>
class ObjectPool
{
  static_assert(BlockCapacity > 0);
  static_assert(BlockCapacity <= std::numeric_limits<uint16>::max());
  static_assert(std::is_nothrow_constructible_v<T>);
  static_assert(std::is_nothrow_destructible_v<T>);

public:
  using Handle = ObjectPoolHandle<HandleTag>;

  ObjectPool() noexcept
  {
    allocate_block();
  }

  ~ObjectPool() noexcept
  {
    err_if(_alive_count != 0, "[ObjectPool] Failed to destruct ObjectPool. Still have objects are undestroied");
  }

  ObjectPool(ObjectPool const&)            = delete;
  ObjectPool(ObjectPool&&)                 = delete;
  ObjectPool& operator=(ObjectPool const&) = delete;
  ObjectPool& operator=(ObjectPool&&)      = delete;

  [[nodiscard]]
  auto alloc() noexcept -> Handle
  {
    if (_free_head != InvalidFreeSlot)
    {
      auto [block_idx, slot_idx] = unpack_slot_index(_free_head);
      auto& block = get_block(block_idx, slot_idx);
      auto* slot  = &block.slots[slot_idx];
      auto* state = &block.states[slot_idx];
      assert(state->next_free != OccupiedSlot && state->generation);
      _free_head = state->next_free;
      std::construct_at(slot->storage());
      state->next_free = OccupiedSlot;
      ++_alive_count;
      return Handle{ static_cast<uint16>(block_idx), static_cast<uint16>(slot_idx), state->generation };
    }

    if (_block_idx >= _blocks.size())
      allocate_block();

    auto block_idx = _block_idx;
    auto slot_idx  = _slot_idx;
    auto& block    = get_block(block_idx, slot_idx);
    auto* slot     = &block.slots[slot_idx];
    auto* state    = &block.states[slot_idx];
    assert(!state->generation);
    std::construct_at(slot->storage());
    state->generation = 1;
    ++_alive_count;

    advance_alloc_cursor();
    return Handle{ static_cast<uint16>(block_idx), static_cast<uint16>(slot_idx), state->generation };
  }

  [[nodiscard]]
  auto get(Handle handle) noexcept -> T*
  {
    assert(handle.valid());
    auto& block = get_block(handle._block_idx, handle._slot_idx);
    assert(block.states[handle._slot_idx].next_free == OccupiedSlot &&
           block.states[handle._slot_idx].generation == handle._generation);
    return block.slots[handle._slot_idx].get();
  }

  auto operator[](Handle handle) noexcept -> T&
  {
    return *get(handle);
  }

  [[nodiscard]]
  auto get(Handle handle) const noexcept -> T const*
  {
    assert(handle.valid());
    auto const& block = get_block(handle._block_idx, handle._slot_idx);
    assert(block.states[handle._slot_idx].next_free == OccupiedSlot &&
           block.states[handle._slot_idx].generation == handle._generation);
    return block.slots[handle._slot_idx].get();
  }

  auto operator[](Handle handle) const noexcept -> T const&
  {
    return *get(handle);
  }

  void free(Handle& handle) noexcept
  {
    assert(handle.valid());
    auto& block = get_block(handle._block_idx, handle._slot_idx);
    auto* slot  = &block.slots[handle._slot_idx];
    auto* state = &block.states[handle._slot_idx];
    assert(state->next_free == OccupiedSlot && state->generation == handle._generation);
    std::destroy_at(slot->get());
    ++state->generation;
    err_if(state->generation == std::numeric_limits<decltype(state->generation)>::max(),
      "[ObjectPool] Failed to destroy object, exceed the max slot generation");
    state->next_free = _free_head;
    _free_head = pack_slot_index(handle._block_idx, handle._slot_idx);
    --_alive_count;
    handle = {};
  }

private:
  static constexpr auto InvalidFreeSlot = std::numeric_limits<uint>::max();
  // A slot index is always below BlockCapacity, so 0xffff cannot be packed.
  static constexpr uint OccupiedSlot = std::numeric_limits<uint16>::max();

  static constexpr auto pack_slot_index(uint16 block_idx, uint16 slot_idx) noexcept -> uint
  {
    return static_cast<uint>(block_idx) << 16 | slot_idx;
  }

  static constexpr auto unpack_slot_index(uint slot_index) noexcept
  {
    return std::pair{
      static_cast<uint16>(slot_index >> 16),
      static_cast<uint16>(slot_index & std::numeric_limits<uint16>::max())
    };
  }

  void allocate_block() noexcept
  {
    err_if(_blocks.size() > std::numeric_limits<uint16>::max(),
      "[ObjectPool] Failed to allocate new block, exceed the max block capacity");
    _blocks.emplace_back(std::make_unique_for_overwrite<Block>());
  }

  void advance_alloc_cursor() noexcept
  {
    if (++_slot_idx == BlockCapacity)
    {
      _slot_idx = 0;
      ++_block_idx;
    }
  }

  auto& get_block(size_t block_idx, uint16 slot_idx) noexcept
  {
    assert(block_idx < _blocks.size() && slot_idx < BlockCapacity);
    return *_blocks[block_idx];
  }

  auto const& get_block(size_t block_idx, uint16 slot_idx) const noexcept
  {
    assert(block_idx < _blocks.size() && slot_idx < BlockCapacity);
    return *_blocks[block_idx];
  }

private:
  struct Slot
  {
    alignas(T) std::byte obj[sizeof(T)];

    auto storage() noexcept -> T*
    {
      return reinterpret_cast<T*>(obj);
    }

    auto get() noexcept -> T*
    {
      return std::launder(storage());
    }

    auto get() const noexcept -> T const*
    {
      return std::launder(reinterpret_cast<T const*>(obj));
    }
  };

  struct State
  {
    uint generation{};
    uint next_free{ OccupiedSlot };
  };

  struct Block
  {
    Slot  slots[BlockCapacity];
    State states[BlockCapacity];
  };

  std::vector<std::unique_ptr<Block>> _blocks;
  uint                                _free_head{ InvalidFreeSlot };
  size_t                              _alive_count{};
  size_t                              _block_idx{};
  uint16                              _slot_idx{};
};

}

export namespace std {

template <typename Tag>
struct hash<tk::ObjectPoolHandle<Tag>>
{
  auto operator()(tk::ObjectPoolHandle<Tag> const& h) const noexcept -> size_t
  {
    return tk::hash(h.pack());
  }
};

}
