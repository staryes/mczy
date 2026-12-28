#include "ContextWalk.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>
#include <vector>

namespace mczy {

namespace {

using Grid = ContextWalker::Grid;
using Unigram = Formosa::Gramambular2::LanguageModel::Unigram;

constexpr char kStart[] = "<s>";
constexpr char kTotal[] = "<total>";

// Tuned on 400 Common Voice sentences that are not in the reported test set.
constexpr double kDiscount = 0.7;
constexpr double kSmoothing = 50;
constexpr double kCorpusWeight = 0.3;   // corpus vs. dictionary word frequency
constexpr double kUnigramWeight = 0.4;  // context-free share of the final score
constexpr double kWordCost = 0.3;       // favors fewer, longer words

// Homophones are ranked by score; the ones further down never win on context.
constexpr size_t kMaxUnigramsPerNode = 40;

// McBopomofoLM puts a hand-added single character this far above the top score.
constexpr double kUserCharacterBoost = 5e-9;

// A copy of a grid node that shows the unigram picked by context. It does not
// count as overridden, since the user did not choose it.
class PickedNode : public Grid::Node {
 public:
  PickedNode(const Grid::Node& node, size_t index) : Grid::Node(node) {
    unigramIter_ = unigrams_.begin() + static_cast<ptrdiff_t>(index);
  }
};

std::string_view nextField(std::string_view& row) {
  size_t end = row.find(' ');
  std::string_view field = row.substr(0, end);
  row.remove_prefix(end == std::string_view::npos ? row.size() : end + 1);
  return field;
}

double toDouble(std::string_view field) {
  return std::strtod(std::string(field).c_str(), nullptr);
}

// Punctuation, letters and spaces. The corpus was split at these.
bool isSymbol(const Grid::Node& node) {
  const std::string& reading = node.reading();
  return reading.empty() || reading[0] == '_' || reading[0] == ' ';
}

// How many of the node's unigrams the search may choose from.
size_t selectableCount(const std::vector<Unigram>& unigrams) {
  const double top = unigrams[0].score();
  for (size_t i = 1; i < unigrams.size(); ++i) {
    const double gap = top - unigrams[i].score();
    if (gap > 0) {
      if (gap < kUserCharacterBoost) return i;
      break;
    }
  }
  return std::min(unigrams.size(), kMaxUnigramsPerNode);
}

}  // namespace

bool ContextWalker::load(const char* path) {
  db_.reset();
  words_.clear();
  file_.close();
  if (!file_.open(path)) return false;
  db_ = McBopomofo::ParselessPhraseDB::CreateValidatedDB(file_.data(),
                                                         file_.length());
  if (db_ != nullptr) {
    totalCount_ = lookUp(kTotal).count;
    if (totalCount_ <= 0) db_.reset();
  }
  return db_ != nullptr;
}

ContextWalker::Word& ContextWalker::lookUp(const std::string& value) {
  auto [it, inserted] = words_.try_emplace(value);
  Word& word = it->second;
  if (inserted) {
    auto rows = db_->findRows(value + " ");
    if (!rows.empty()) {
      std::string_view row = rows[0];
      row.remove_prefix(value.size() + 1);
      word.count = toDouble(nextField(row));
      word.bestScore = toDouble(nextField(row));
      word.next = row;
    }
  }
  return word;
}

void ContextWalker::parseFollowing(Word& word) {
  word.parsed = true;
  double seen = 0;
  for (std::string_view row = word.next; !row.empty();) {
    std::string_view value = nextField(row);
    double count = toDouble(nextField(row));
    word.following.emplace(value, count);
    seen += count - kDiscount;
  }
  word.backoff = std::max(0.02, 1 - seen / (word.count + kSmoothing));
}

// Log probability of the word after the previous one: absolute discounting over
// the corpus counts, backing off to (and mixed with) the word's own frequency.
double ContextWalker::score(Word& previous, const Word& word,
                            const std::string& value, double unigramScore) {
  if (!previous.parsed) parseFollowing(previous);

  // Counts are per word, not per reading. Scale them down for a reading the
  // dictionary rates below the word's main one.
  double readingShare =
      word.count > 0 ? std::pow(10, std::min(0.0, unigramScore - word.bestScore))
                     : 0;
  double own = (1 - kCorpusWeight) * std::pow(10, unigramScore) +
               kCorpusWeight * readingShare * word.count / totalCount_;
  double following = 0;
  auto it = previous.following.find(value);
  if (it != previous.following.end()) {
    following = readingShare * (it->second - kDiscount) /
                (previous.count + kSmoothing);
  }
  return std::log10((1 - kUnigramWeight) * (following + previous.backoff * own) +
                    kUnigramWeight * own);
}

Grid::WalkResult ContextWalker::walk(Grid& grid) {
  const size_t length = grid.length();
  if (db_ == nullptr || length == 0) return grid.walk();

  // Best path ending with a given word at a given position.
  struct State {
    Word* word;
    double score = -std::numeric_limits<double>::infinity();
    size_t from = 0;       // position the word starts at
    size_t previous = 0;   // index into states[from]
    Grid::NodePtr node;
    size_t unigram = 0;
  };
  std::vector<std::vector<State>> states(length + 1);
  Word& start = lookUp(kStart);
  states[0].push_back(State{.word = &start, .score = 0});

  size_t edges = 0;
  for (size_t from = 0; from < length; ++from) {
    const Grid::Span& span = grid.spans()[from];
    for (size_t len = 1; len <= span.maxLength(); ++len) {
      const Grid::NodePtr& node = span.nodeOf(len);
      if (node == nullptr) continue;
      const std::vector<Unigram>& unigrams = node->unigrams();
      const bool overridden = node->isOverridden();

      // Scores that must hold whatever the context: the user's own choice,
      // phrases from the user's dictionary (scored 0), and symbols.
      const bool fixedScore =
          node->score() == Grid::Node::kOverridingScore ||
          node->score() >= 0 || isSymbol(*node);
      const size_t count = fixedScore ? 1 : selectableCount(unigrams);

      State first{.word = &start, .from = from, .node = node};
      std::vector<State>& arrivals = states[from + len];
      const size_t firstArrival = arrivals.size();
      for (size_t i = 0; i < count; ++i) {
        const std::string& value = unigrams[i].value();
        State state = first;
        state.unigram = i;
        if (!isSymbol(*node)) state.word = &lookUp(value);
        for (size_t p = 0; p < states[from].size(); ++p) {
          ++edges;
          const State& previous = states[from][p];
          double total = previous.score +
                         (fixedScore ? node->score()
                                     : score(*previous.word, *state.word, value,
                                             unigrams[i].score()) -
                                           kWordCost);
          if (total > state.score) {
            state.score = total;
            state.previous = p;
          }
        }
        arrivals.push_back(std::move(state));
      }

      if (overridden) {
        // A suggestion from recent choices borrows the best score at this node,
        // as it does in ReadingGrid; a direct choice has only one to take.
        auto best = std::max_element(
            arrivals.begin() + static_cast<ptrdiff_t>(firstArrival),
            arrivals.end(),
            [](const State& a, const State& b) { return a.score < b.score; });
        State chosen = *best;
        if (!isSymbol(*node)) chosen.word = &lookUp(node->value());
        arrivals.resize(firstArrival);
        arrivals.push_back(std::move(chosen));
      }
    }
  }

  Grid::WalkResult result;
  result.totalReadings = length;
  result.vertices = length;
  result.edges = edges;
  const std::vector<State>& last = states[length];
  const State* state = &*std::max_element(
      last.begin(), last.end(),
      [](const State& a, const State& b) { return a.score < b.score; });
  while (state->node != nullptr) {
    // Overridden nodes already show the right value.
    const bool picked = state->unigram > 0 && !state->node->isOverridden();
    result.nodes.push_back(
        picked ? std::make_shared<PickedNode>(*state->node, state->unigram)
               : state->node);
    state = &states[state->from][state->previous];
  }
  std::reverse(result.nodes.begin(), result.nodes.end());
  return result;
}

ContextWalker& contextWalker() {
  static ContextWalker walker;
  return walker;
}

}  // namespace mczy
