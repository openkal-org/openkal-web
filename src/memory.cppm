// openkal.memory and openkal.region: a program's memory, given out and reached for.
export module openkal.web:memory;
import std;
import :process;
import :types;

export namespace okweb::memory {

inline constexpr Size kGranularity = 4096;

// A range that can be read and written; zeroed where it is asked to be. Zero where there is none.
Size take(Process& process, Size size, Size alignment, bool zeroed);
void give_back(Process& process, Size address, Size size);

Word allocate(Guard& guard, Word size, Word alignment);
void release(Guard& guard, Word address, Word size);
int info(Guard& guard, Word out);

Word reserve(Guard& guard, Word size, Word alignment, Size flags);
int commit(Guard& guard, Word address, Word size);
int decommit(Guard& guard, Word address, Word size);
int discard(Word address, Word size);

}  // namespace okweb::memory
