// Sentence conversion that also looks at which words tend to follow each other.
//
// McBopomofo's ReadingGrid::walk() scores every word on its own, so homophones
// such as 在/再 always resolve to the more common one. ContextWalker searches the
// same grid but adds how often a word follows the previous one. It only reads the
// grid through its public API, so the vendored sources stay untouched.

#ifndef MCZY_CONTEXTWALK_H_
#define MCZY_CONTEXTWALK_H_

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Engine/MemoryMappedFile.h"
#include "Engine/ParselessPhraseDB.h"
#include "Engine/gramambular2/reading_grid.h"

namespace mczy {

class ContextWalker {
 public:
  using Grid = Formosa::Gramambular2::ReadingGrid;

  // Loads a file made by context/build.py. Without one, walk() is the grid's own.
  bool load(const char* path);

  Grid::WalkResult walk(Grid& grid);

 private:
  struct Word {
    double count = 0;
    double bestScore = 0;    // highest score among the word's readings
    std::string_view next;   // unparsed "word count word count ..."
    bool parsed = false;
    std::unordered_map<std::string_view, double> following;
    double backoff = 1;      // probability left for words never seen after it
  };

  Word& lookUp(const std::string& value);
  void parseFollowing(Word& word);
  double score(Word& previous, const Word& word, const std::string& value,
               double unigramScore);

  McBopomofo::MemoryMappedFile file_;
  std::unique_ptr<McBopomofo::ParselessPhraseDB> db_;
  std::unordered_map<std::string, Word> words_;
  double totalCount_ = 0;
};

// The one KeyHandler::walk() uses (see CMakeLists.txt).
ContextWalker& contextWalker();

}  // namespace mczy

#endif  // MCZY_CONTEXTWALK_H_
