// The transcript check with no model: keys, splits, merges, names, mishearings, failures.
#include "internal.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using stt::CheckText;
using stt::Mishearings;
using Words = std::vector<std::string>;

Words Unheard(const std::string& meant, const std::string& heard, const Mishearings& mishearings = {}) {
    Words out;
    for (const stt::Unheard& word : CheckText(meant, heard, mishearings).unheard) {
        out.push_back(word.word);
    }
    return out;
}

Mishearings Known() {
    Mishearings known;
    known.Add("whine", "wine");
    return known;
}

// Whether `a` in the meant text matches `b` in the transcript, inside a neutral sentence so the
// word is neither a clip's first word nor after a full stop.
bool Same(const std::string& a, const std::string& b, const Mishearings& mishearings = {}) {
    return Unheard("we saw " + a + " today", "we saw " + b + " today", mishearings).empty();
}

// ---------------------------------------------------------------------------------------------

TEST(KeyTest, PossessiveYearOrdinal) {
    EXPECT_EQ(stt::internal::Key("Holmes's,"), "holmes");
    EXPECT_EQ(stt::internal::Key("Holmes\xE2\x80\x99s,"), "holmes");
    EXPECT_EQ(stt::internal::Key("1912"), "nineteentwelve");
    EXPECT_EQ(stt::internal::Key("14th"), "fourteenth");
    EXPECT_EQ(stt::internal::Key("4,000"), "fourthousand");
    EXPECT_EQ(stt::internal::Key("33-year"), "thirtythreeyear");
    EXPECT_EQ(stt::internal::Key("2.40"), "twoforty");
    EXPECT_EQ(stt::internal::Key("\xE2\x80\x9C" "claims" "\xE2\x80\x9D"), "claims");
    EXPECT_EQ(stt::internal::Key("--"), "");
}

TEST(NumbersTest, WordsOrdinalsYears) {
    using namespace stt::internal;
    EXPECT_EQ(NumberWords(0), "zero");
    EXPECT_EQ(NumberWords(42), "forty-two");
    EXPECT_EQ(NumberWords(740000), "seven hundred and forty thousand");
    EXPECT_EQ(NumberWords(1005), "one thousand and five");
    EXPECT_EQ(NumberWords(27559), "twenty-seven thousand five hundred and fifty-nine");
    EXPECT_EQ(Ordinal(21), "twenty-first");
    EXPECT_EQ(Ordinal(12), "twelfth");
    EXPECT_EQ(Ordinal(40), "fortieth");
    EXPECT_EQ(Year(1891), "eighteen ninety-one");
    EXPECT_EQ(Year(1900), "nineteen hundred");
    EXPECT_EQ(Year(2005), "two thousand and five");
    EXPECT_EQ(Year(1907), "nineteen oh seven");
}

TEST(CheckWordsTest, SplitsAtSpacesAndDashesBetweenWords) {
    EXPECT_EQ(stt::CheckWords("the band\xE2\x80\x94the speckled  band!"), (Words{"the", "band", "the", "speckled", "band!"}));
    EXPECT_EQ(stt::CheckWords("one \xE2\x80\x94 two - three"), (Words{"one", "two", "three"}));
    EXPECT_EQ(stt::CheckWords(""), Words{});
}

// --- sentences: the alignment of meant and heard words ---

TEST(AlignTest, NumbersDatesSplitsNames) {
    const Mishearings known = Known();
    EXPECT_EQ(Unheard("On the fourteenth of March, nineteen ten the mill opened.",
                      "On the 14th of March 1910 the mill opened.", known),
              Words{});
    EXPECT_EQ(Unheard("Dr. Roylott sent a poisonous snake into Julia's room.",
                      "Dr. Roy Lot sent a poisonous snake into Julia's room.", known),
              Words{});
    EXPECT_EQ(Unheard("a long drawn catlike whine, which told us", "a long-drawn cat-like wine, which told us", known),
              Words{});
    EXPECT_EQ(Unheard("Clara Haydon wrote the note.", "Clara Hadon wrote the note.", known), Words{});
    EXPECT_EQ(Unheard("Roylott sent the snake at last.", "Royal Ot sent the snake at last.", known), Words{});
    EXPECT_EQ(Unheard("The doctor saw the marks on the door.", "The dog saw the cat on the floor.", known),
              (Words{"doctor", "marks", "door."}));
    EXPECT_EQ(Unheard("He opened the safe and took the letter.", "He opened the safe.", known),
              (Words{"and", "took", "the", "letter."}));
    EXPECT_EQ(Unheard("the band, the speckled band", "um the band the the speckled band", known), Words{});
    EXPECT_EQ(Unheard("It is indorsed, I presume.", "It is endorsed, I presumed.", known), Words{});
    EXPECT_EQ(Unheard("Driving back from Coombe Tracey he came.", "Driving back from Koom Tracy he came.", known),
              Words{});
    EXPECT_EQ(Unheard("It is the bed of the man.", "It is the bad of the man.", known), Words{"bed"});
    EXPECT_EQ(Unheard("Four thousand francs in gold.", "4,000 francs in gold.", known), Words{});
    EXPECT_EQ(Unheard("At about two forty a.m. he called.", "At about 2.40 a.m. he called.", known), Words{});
}

TEST(AlignTest, OrdinalsPercentHyphenatedNumbersLettersJoinedToDigits) {
    EXPECT_EQ(Unheard("On March eleventh, twenty twenty-four, the club", "On March 11, 2024, the club"), Words{});
    EXPECT_EQ(Unheard("the river went down 4.34 percent.", "the river went down 4.34%."), Words{});
    EXPECT_EQ(Unheard("in the 33-year history of", "in the 33-year history of"), Words{});
    EXPECT_EQ(Unheard("The 63-year-old has been mayor.", "The 63-year-old has been mayor."), Words{});
    EXPECT_EQ(Unheard("E-5 states that the gate", "E5 states that the gate"), Words{});
    EXPECT_EQ(Unheard("What is new. E forty-four states that", "What is new, E-44 states that"), Words{});
    EXPECT_EQ(Unheard("From the log. October ninth, twenty twenty-four, seventeen oh seven and fifteen seconds",
                      "From the log, October 9, 2024, 17.07 and 15 seconds."),
              Words{});
    EXPECT_EQ(Unheard("The club invited Noor H. Vale.", "The club invited Nora H. Vale."), Words{});
    EXPECT_EQ(Unheard("It sent a Form 7-B that day.", "It sent a Form 7B that day."), Words{});
}

// The caller states a pronunciation in letters, not in any speech engine's phoneme markup.
TEST(AlignTest, AWordGivenAPronunciationIsHeardByItsSound) {
    Mishearings lexicon;
    lexicon.AddSoundsLike("Xinhua", "shinhwah");
    lexicon.AddSoundsLike("Zhou", "joe");
    lexicon.AddSoundsLike("Phelan", "feelun");
    EXPECT_EQ(Unheard("News. Xinhua report of a", "News. Xinhua report of a", lexicon), Words{});
    EXPECT_EQ(Unheard("Meilin Zhou's post that it was", "Meilin Jou's post that it was", lexicon), Words{});
    EXPECT_EQ(Unheard("News. Xinhua report of a", "News, Shenhua report of a", lexicon), Words{});
    // Heard as what the pronunciation says, however it is spelled; an unrelated word still
    // does not match.
    EXPECT_EQ(Unheard("News. Xinhua reported that", "News, Shinwah reported that", lexicon), Words{});
    EXPECT_EQ(Unheard("Clara Phelan wrote.", "Clara Felan wrote.", lexicon), Words{});
    EXPECT_EQ(Unheard("News. Xinhua reported that", "News, Chinese reported that", lexicon), Words{"Xinhua"});
}

TEST(AlignTest, AnOpeningArticleMayBeDropped) {
    EXPECT_EQ(Unheard("A word before the concert. This is new.", "Word before the concert, this is new."), Words{});
    EXPECT_EQ(Unheard("The story. It began.", "Story. It began."), Words{});
    EXPECT_EQ(Unheard("It was a word before the concert.", "It was word before the concert."), Words{"a"});
}

TEST(AlignTest, NamesAndRespellingsBySound) {
    EXPECT_EQ(Unheard("as told by our Rosalba Toh-lee-meh and reported", "as told by our Rosalba Tolima and reported"),
              Words{});
    EXPECT_EQ(Unheard("writing as at K T Bye-lander, at Oo-fahl Martin", "writing as at KT Bilander, at Ophel Martin"),
              Words{});
    EXPECT_EQ(Unheard("with Kass still acting chair", "with Castill acting chair"), Words{});
    EXPECT_EQ(Unheard("Victor Nawsell quoting neighbours", "Victor Knossel quoting neighbours"), Words{});
    EXPECT_EQ(Unheard("at Garden Shed double-oh seven, and", "at Garden Shed 007, and"), Words{});
    EXPECT_EQ(Unheard("tuned to Radio B X Q F to listen", "tuned to Radio BXQF to listen"), Words{});
    // Never a dropped or different word.
    EXPECT_EQ(Unheard("Norfield ousts Martin Hale amid reports", "Norfield Ouste, Martin Hale amid reports"),
              Words{"ousts"});
    EXPECT_EQ(Unheard("the notes on K do offer reasons", "the notes on K-DU offer reasons"), Words{"do"});
    EXPECT_EQ(Unheard("The doctor saw the marks.", "The dog saw the cat."), (Words{"doctor", "marks."}));
    // A single initial ends no sentence: the name after it may be heard joined to the next word.
    EXPECT_EQ(Unheard("Minutes. Annette M. Kass stayed Norfield's chair",
                      "Minutes. Anette M. Castade, NORFIELD's Chair"),
              Words{});
}

TEST(AlignTest, BritishSpellingsHeardTheAmericanWay) {
    EXPECT_EQ(Unheard("the country at the centre of the case", "the country at the center of the case"), Words{});
    EXPECT_EQ(Unheard("Its colours, the metres and theatres were analysed.",
                      "Its colors, the meters and theaters were analyzed."),
              Words{});
    EXPECT_EQ(Unheard("They organised the defence and the catalogue.", "They organized the defense and the catalog."),
              Words{});
    EXPECT_EQ(Unheard("the centre of gravity", "the cancer of gravity"), Words{"centre"});
    EXPECT_EQ(Unheard("four acres", "for acers"), (Words{"four", "acres"}));
}

TEST(AlignTest, InflectionsClockTimesMoney) {
    EXPECT_EQ(Unheard("Was the reasoning in those inquiries sound?", "Was the reasoning in those inquiry sound?"),
              Words{});
    EXPECT_EQ(Unheard("That match is the night it describes.", "That matches the night it describes."), Words{});
    EXPECT_EQ(Unheard("At about two forty a.m. Mr. Hale called.", "At about 2.40am Mr Hale called."), Words{});
    EXPECT_EQ(Unheard("The bell rang just about one ten and one fifteen.", "The bell rang just about 110 and 1.15."),
              Words{});
    EXPECT_EQ(Unheard("At four thirty the baker's van came.", "At 4.3 the bakers van came."), Words{});
    EXPECT_EQ(Unheard("from about twelve forty-five to one forty-five. At two forty he",
                      "from about 1245 to 145. At 240 he"),
              Words{});
    EXPECT_EQ(Unheard("at about one fifteen, but", "at about 115, but"), Words{});
    EXPECT_EQ(Unheard("at eight hundred dollars a year.", "at $800 a year."), Words{});
    EXPECT_EQ(Unheard("a budget of about seven hundred and forty thousand dollars through September",
                      "a budget of about $740,000 through September"),
              Words{});
    EXPECT_EQ(Unheard("moving almost five hundred billion dollars in world trade.",
                      "moving almost $500 billion in world trade."),
              Words{});
    EXPECT_EQ(Unheard("has lent the two $1.63 million since June", "has lent the two $1.63 million since June"),
              Words{});
    EXPECT_EQ(Unheard("has lent the two $1.63 million since June", "has lent the two $1.36 million since June"),
              Words{"$1.63"});
    // Four digits from 1000 to 2099 are a year or a count, with or without a comma.
    EXPECT_EQ(Unheard("and one thousand five hundred people came.", "and 1,500 people came."), Words{});
    EXPECT_EQ(Unheard("and one thousand five hundred people came.", "and 1500 people came."), Words{});
    EXPECT_EQ(Unheard("In fifteen hundred he sailed.", "In 1500 he sailed."), Words{});
    EXPECT_EQ(Unheard("and one thousand five hundred people came.", "and 1,600 people came."),
              (Words{"one", "thousand", "five", "hundred"}));
    EXPECT_EQ(Unheard("a budget of about seven hundred and forty thousand dollars through",
                      "a budget of about $750,000 through"),
              (Words{"seven", "hundred", "and", "forty", "thousand"}));
    EXPECT_EQ(Unheard("the questions teachers planned to ask", "the questions teachers plan to ask"), Words{});
    EXPECT_EQ(Unheard("He planned it.", "He plane it."), Words{"planned"});
    EXPECT_EQ(Unheard("On the 14th of June the fair", "On 14 June the fair"), Words{});
    EXPECT_EQ(Unheard("Nolan opened the village book inquiry on 2 May",
                      "Nolan opened the village Booking Quiry on 2 May"),
              Words{});
}

TEST(AlignTest, DigitsReadOneByOne) {
    const std::string call_number = "Number three forty-one K T two seven five five nine (Upper Shelf of Cabinet)";
    EXPECT_EQ(Unheard(call_number, "number 341 KT 27,559, Upper Shelf of Cabinet."), Words{});
    EXPECT_EQ(Unheard(call_number, "number 341K T27559, Upper Shelf of Cabinet."), Words{});
    EXPECT_EQ(Unheard(call_number, "number 341KT 275 59, Upper Shelf of Cabinet."), Words{});
    EXPECT_EQ(Unheard(call_number, "number 3 41 KT 2 7 5 5 9, Upper Shelf of Cabinet."), Words{});
    EXPECT_EQ(Unheard(call_number, "number 341 KT 27,558, Upper Shelf of Cabinet."),
              (Words{"two", "seven", "five", "five", "nine"}));
    EXPECT_EQ(Unheard("He counted one two three and stopped.", "He counted 123 and stopped."), Words{});
}

TEST(AlignTest, APhraseMishearingMatchesOnlyItsOwnWordsInOrder) {
    Mishearings phrases = Known();
    phrases.Add("Nguyen go", "Wingo");
    phrases.Add("and return", "in return");
    EXPECT_EQ(Unheard("letting Linh Nguyen go over", "letting Linh, Wingo over", phrases), Words{});
    EXPECT_EQ(Unheard("The Loss and Return of", "the loss in return of", phrases), Words{});
    EXPECT_EQ(Unheard("bread and butter", "bread in butter", phrases), Words{"and"});
}

TEST(AlignTest, TheFailureNamesTheWord) {
    EXPECT_EQ(Unheard("The doctor saw the marks.", "The dog saw the marks.", Known()), Words{"doctor"});
    const stt::CheckResult result = CheckText("The doctor saw the marks.", "The dog saw the marks.");
    ASSERT_EQ(result.unheard.size(), 1u);
    EXPECT_EQ(result.unheard[0].index, 1u);
    EXPECT_EQ(result.meant_words, 5u);
    EXPECT_FALSE(result.Ok());
}

TEST(AlignTest, HeardWord) {
    EXPECT_TRUE(stt::HeardWord("Vandeleur", "Mr. and Mrs. Vandalar", Known()));
    EXPECT_FALSE(stt::HeardWord("madam", "the recital", Known()));
    EXPECT_TRUE(stt::HeardWord("madam.", "Madam"));
    EXPECT_TRUE(stt::HeardWord("whine,", "a wine", Known()));
    EXPECT_FALSE(stt::HeardWord("whine,", "a wine"));
}

TEST(AlignTest, WordTimes) {
    const Words meant = stt::CheckWords("I believe you, madam. The end.");
    const std::vector<stt::Word> timed = {{"I", 0, 1}, {"believe", 1, 2}, {"you", 2, 3}, {",", 3, 3}, {"madam", 3, 4}};
    const auto times = stt::internal::WordTimes(meant, timed);
    ASSERT_EQ(times.size(), 4u);
    EXPECT_EQ(times[3].index, 3u);
    EXPECT_EQ(times[3].start, 3);
    EXPECT_EQ(times[3].end, 4);
}

// --- single words: which pairs count as the same word ---

TEST(WordPairTest, SameWords) {
    EXPECT_TRUE(Same("Bob", "Bob,"));
    EXPECT_TRUE(Same("appeal", "Appeal"));
    EXPECT_TRUE(Same("\"We", "We"));
    EXPECT_TRUE(Same("all", "\"all"));
    EXPECT_TRUE(Same("'agreement'", "\"agreement\""));
    EXPECT_TRUE(Same("(they", "they"));
    EXPECT_TRUE(Same("broke)", "broke"));
    EXPECT_TRUE(Same("[interest]", "interest"));
    EXPECT_TRUE(Same("economy.", "economy"));
    EXPECT_TRUE(Same("U.S.", "U. S."));
    EXPECT_TRUE(Same("hello!", "hello"));
    EXPECT_TRUE(Same("long-standing", "longstanding"));
    EXPECT_TRUE(Same("longstanding", "long-standing"));
    EXPECT_TRUE(Same("co-founder", "cofounder"));
    EXPECT_TRUE(Same("sincerity:", "sincerity,"));
    EXPECT_TRUE(Same("sincerity\xEF\xBC\x9A", "sincerity,"));  // full-width colon
    EXPECT_TRUE(Same("\xE2\x80\x9C" "claims" "\xE2\x80\x9D", "\"claims\""));
    EXPECT_TRUE(Same("\xE2\x80\x9C" "claims", "\"claims"));
    EXPECT_TRUE(Same("claims" "\xE2\x80\x9D", "claims\""));
    EXPECT_TRUE(Same("fourteen.", "14."));
    EXPECT_TRUE(Same("14.", "fourteen."));
    EXPECT_TRUE(Same("foo\")", "foo"));
    EXPECT_TRUE(Same("(\"foo", "foo"));
}

TEST(WordPairTest, NamesHeardWithACloseSpelling) {
    // A capitalized word inside a sentence is a name and matches a near spelling.
    EXPECT_TRUE(Same("Kleyer", "Klyer"));
    EXPECT_TRUE(Same("Kleyer's", "Klyer's"));
    EXPECT_TRUE(Same("Kleyer,", "Klyer,"));
    EXPECT_TRUE(Same("Nason", "Nasson,"));
    EXPECT_TRUE(Same("Molly", "Mollie"));
    EXPECT_TRUE(Same("Crabapple", "Crabepple,"));
    EXPECT_TRUE(Same("Mathya", "Matia"));
    EXPECT_TRUE(Same("Brezhnevka's", "Brezhnevkas"));
}

TEST(WordPairTest, DifferentWords) {
    EXPECT_FALSE(Same("it's", "it\"s"));
    EXPECT_FALSE(Same("economy", "economic"));
    EXPECT_FALSE(Same("agreement", "quarrel"));
    EXPECT_FALSE(Same("great", "good"));
    EXPECT_FALSE(Same("fourteen.", "15."));
    EXPECT_FALSE(Same("is", "i"));
    EXPECT_FALSE(Same("doorposts:", "door"));
    EXPECT_FALSE(Same("this", "that"));
    EXPECT_FALSE(Same("12:30", "12:31"));
    EXPECT_TRUE(Same("12:30", "12:30"));
}

TEST(WordPairTest, PluralsPossessivesInflections) {
    EXPECT_TRUE(Same("tradition", "traditions"));
    EXPECT_TRUE(Same("traditions,", "tradition"));
    EXPECT_TRUE(Same("class", "classes"));
    EXPECT_TRUE(Same("fail", "failed"));
    EXPECT_TRUE(Same("happened", "happen"));
    EXPECT_TRUE(Same("stem", "stemmed"));
    EXPECT_TRUE(Same("stemmed", "stem"));
    EXPECT_TRUE(Same("compare", "compared"));
    EXPECT_TRUE(Same("cataloging", "cataloguing"));
    EXPECT_TRUE(Same("muddied", "mudded"));
    EXPECT_TRUE(Same("carvings'", "carving's"));
    EXPECT_TRUE(Same("dog's", "dogs'"));
    EXPECT_TRUE(Same("centers", "center's"));
    EXPECT_TRUE(Same("center's,", "Centers,"));
}

TEST(WordPairTest, ChapterAndVerseHeardAsTwoNumbers) {
    EXPECT_TRUE(Same("forty:twenty-two,", "40, 22,"));
    EXPECT_TRUE(Same("eight:twenty-seven,", "8, 27,"));
    EXPECT_TRUE(Same("8:27,", "8, 27,"));
    EXPECT_FALSE(Same("forty:twenty-two,", "40, 23,"));
}

TEST(WordPairTest, SymbolsTheMeantTextDoesNotSpell) {
    // "+" and "=" are not words: whatever is heard for them costs nothing.
    EXPECT_EQ(Unheard("two + two = four", "two plus two equals four"), Words{});
}

TEST(WordPairTest, JoinedAndSplitWordsWithoutAnException) {
    EXPECT_EQ(Unheard("the Fen Riders came", "the Fenriders came"), Words{});
    EXPECT_EQ(Unheard("it took a count of them", "it took account of them"), Words{});
    EXPECT_EQ(Unheard("called Du Jour: by some", "called due-jure, by some"), Words{});
}

TEST(WordPairTest, PairsNoRuleCoversAreForTheCallerToList) {
    // No general rule covers these. They belong to a voice and a vocabulary, so the library ships
    // none and a caller supplies them.
    EXPECT_FALSE(Same("gray", "grey"));
    EXPECT_FALSE(Same("whether", "weather"));
    EXPECT_FALSE(Same("unrealistic,", "realistic,"));
    EXPECT_FALSE(Same("correspondence", "correspondents"));
    EXPECT_FALSE(Same("elm-oak", "helmet"));
    Mishearings listed;
    listed.Add("gray", "grey");
    listed.Add("whether", "weather");
    listed.Add("unrealistic", "realistic");
    listed.Add("correspondence", "correspondents");
    listed.Add("elm-oak", "helmet");
    EXPECT_TRUE(Same("gray", "grey", listed));
    EXPECT_TRUE(Same("whether", "weather", listed));
    EXPECT_TRUE(Same("unrealistic,", "realistic,", listed));
    EXPECT_TRUE(Same("correspondence", "correspondents", listed));
    EXPECT_TRUE(Same("elm-oak", "helmet", listed));
    // An entry is one-directional: what may be heard for a said word.
    EXPECT_FALSE(Same("grey", "gray", listed));
}

// --- what a recognizer is seen to do with correct speech, and with faulty speech ---

TEST(RecognizerWritingTest, TheRecognizersOwnWritingIsNotAFault) {
    // "dot com" written as ".com", "Junior" as "Jr.".
    EXPECT_EQ(Unheard("He posted it on example dot com that night.", "He posted it on example.com that night."), Words{});
    EXPECT_EQ(Unheard("Find it at dot com addresses only.", "Find it at .com addresses only."), Words{});
    EXPECT_EQ(Unheard("Robert Ellery Junior said so.", "Robert Ellery Jr. said so."), Words{});
    EXPECT_EQ(Unheard("John Smith Senior agreed.", "John Smith Sr. agreed."), Words{});
    // A different address is still a different address.
    EXPECT_EQ(Unheard("He posted it on example dot com that night.", "He posted it on sample.org that night."),
              (Words{"example", "dot", "com"}));
}

TEST(RecognizerWritingTest, AConstantMishearingIsFlaggedUntilTheCallerListsIt) {
    // "taxi, a" heard as "taxier", "holder so" as "hold us": the speech may be right every time,
    // but only the caller can know that.
    EXPECT_EQ(Unheard("From the taxi, a person who knew him.", "From the taxier person who knew him."),
              Words{"taxi,"});
    EXPECT_EQ(Unheard("the record holder so named", "the record hold us named"), (Words{"holder", "so"}));
    Mishearings listed;
    listed.Add("taxi a", "taxier");
    listed.Add("holder so", "hold us");
    EXPECT_EQ(Unheard("From the taxi, a person who knew him.", "From the taxier person who knew him.", listed), Words{});
    EXPECT_EQ(Unheard("the record holder so named", "the record hold us named", listed), Words{});
}

TEST(RecognizerWritingTest, AWordThatMayBeCutIsFlagged) {
    // Half of the word is missing from the transcript: possibly a real fault in the audio.
    EXPECT_EQ(Unheard("He closed it with the button-hook and left.", "He closed it with in the button and left."),
              Words{"button-hook"});
}

// What the check lets through today. Not wanted behaviour: recorded so a change is noticed.
TEST(KnownLimitTest, ANameMayDifferByHalfItsLetters) {
    // A name may differ by two letters, or half its length. So "Morgue" heard as "org" passes
    // (three edits of six letters), and a two-letter name matches any other.
    EXPECT_EQ(Unheard("The Murders in the Rue Morgue began.", "The murders in the room org began."), Words{"Rue"});
    EXPECT_TRUE(Same("US", "UK"));
}

TEST(KnownLimitTest, AShortWordBeforeALongOneMayVanish) {
    // "a person" heard as "person": the pair is one letter from the heard word.
    EXPECT_EQ(Unheard("He was a person of note.", "He was person of note."), Words{});
}

// --- re-hearing an unheard word, with a recognizer that reads from a script ---

class ScriptedRecognizer : public stt::Recognizer {
   public:
    ScriptedRecognizer(stt::Transcript whole, std::string cut) : whole_(std::move(whole)), cut_(std::move(cut)) {}

    stt::Transcript Transcribe(const stt::Audio& audio, const stt::TranscribeOptions&) override {
        if (calls_++ == 0) {
            return whole_;
        }
        cuts_.push_back(audio.Seconds());
        stt::Transcript t;
        t.text = cut_;
        return t;
    }
    stt::Identity GetIdentity() const override { return {}; }

    const std::vector<double>& cuts() const { return cuts_; }

   private:
    stt::Transcript whole_;
    std::string cut_;
    int calls_ = 0;
    std::vector<double> cuts_;
};

stt::Audio Silence(double seconds) {
    stt::Audio audio;
    audio.sample_rate = 1000;
    audio.samples.assign(static_cast<std::size_t>(seconds * 1000), 0.0f);
    return audio;
}

stt::Transcript BelieveYou() {
    stt::Transcript t;
    t.text = "I entirely believe you.";
    t.words = {{"I", 0.0, 0.2}, {"entirely", 0.2, 0.9}, {"believe", 0.9, 1.4}, {"you.", 1.4, 1.7}};
    t.duration = 3.0;
    return t;
}

TEST(RehearTest, AWordHeardInItsOwnCutIsAccepted) {
    ScriptedRecognizer recognizer(BelieveYou(), "Madam.");
    const stt::CheckResult result = stt::CheckAudio(recognizer, Silence(3.0), "I entirely believe you, madam.");
    EXPECT_TRUE(result.Ok());
    ASSERT_EQ(result.reheard.size(), 1u);
    EXPECT_EQ(result.reheard[0].word, "madam.");
    EXPECT_EQ(result.reheard[0].index, 4u);
    // No time was given for the word: the cut runs from the end of "you." (1.7 s) to the end of
    // the audio (3.0 s), with 0.4 s before it.
    ASSERT_EQ(recognizer.cuts().size(), 1u);
    EXPECT_NEAR(recognizer.cuts()[0], 1.7, 0.01);
}

TEST(RehearTest, TheCallersWordTimesPlaceTheCut) {
    ScriptedRecognizer recognizer(BelieveYou(), "Madam.");
    stt::CheckOptions options;
    options.meant_times = {{"I", 0.0, 0.2}, {"entirely", 0.2, 0.9}, {"believe", 0.9, 1.4},
                           {"you", 1.4, 1.7}, {",", 1.7, 1.7},      {"madam", 2.0, 2.5}};
    const stt::CheckResult result = stt::CheckAudio(recognizer, Silence(3.0), "I entirely believe you, madam.", options);
    EXPECT_TRUE(result.Ok());
    ASSERT_EQ(recognizer.cuts().size(), 1u);
    EXPECT_NEAR(recognizer.cuts()[0], 0.5 + 2 * 0.4, 0.01);
}

TEST(RehearTest, AWordNotHeardInItsCutStaysUnheardWithItsPlace) {
    ScriptedRecognizer recognizer(BelieveYou(), "Thank you.");
    const stt::CheckResult result = stt::CheckAudio(recognizer, Silence(3.0), "I entirely believe you, madam.");
    ASSERT_EQ(result.unheard.size(), 1u);
    EXPECT_EQ(result.unheard[0].word, "madam.");
    ASSERT_TRUE(result.unheard[0].start.has_value());
    EXPECT_NEAR(*result.unheard[0].start, 1.7, 1e-9);
    EXPECT_NEAR(*result.unheard[0].end, 3.0, 1e-9);
    EXPECT_TRUE(result.reheard.empty());
}

TEST(RehearTest, AWrongWordIsPlacedBetweenItsNeighbours) {
    stt::Transcript whole;
    whole.text = "The dog saw the marks.";
    whole.words = {{"The", 0.0, 0.2}, {"dog", 0.3, 0.7}, {"saw", 0.8, 1.0}, {"the", 1.0, 1.1}, {"marks.", 1.1, 1.6}};
    ScriptedRecognizer recognizer(whole, "dog");
    const stt::CheckResult result = stt::CheckAudio(recognizer, Silence(2.0), "The doctor saw the marks.");
    ASSERT_EQ(result.unheard.size(), 1u);
    EXPECT_EQ(result.unheard[0].word, "doctor");
    // Between the matched words on either side, "The" and "saw": where "dog" was heard.
    EXPECT_NEAR(*result.unheard[0].start, 0.2, 1e-9);
    EXPECT_NEAR(*result.unheard[0].end, 0.8, 1e-9);
}

/// Answers each call with the next text of its script.
class CutByCutRecognizer : public stt::Recognizer {
   public:
    explicit CutByCutRecognizer(std::vector<std::string> texts) : texts_(std::move(texts)) {}
    stt::Transcript Transcribe(const stt::Audio& audio, const stt::TranscribeOptions&) override {
        seconds.push_back(audio.Seconds());
        stt::Transcript t;
        t.text = texts_.at(seconds.size() - 1);
        return t;
    }
    stt::Identity GetIdentity() const override { return {}; }
    std::vector<double> seconds;

   private:
    std::vector<std::string> texts_;
};

stt::CheckOptions TimesOfLanternsLine() {
    stt::CheckOptions options;
    options.meant_times = {{"Eight", 0.0, 0.5}, {"lanterns.", 0.5, 1.0}, {"You", 1.2, 1.4},
                           {"carry", 1.4, 1.8}, {"the", 1.8, 1.9},      {"rope.", 1.9, 2.4}};
    return options;
}

TEST(RehearTest, WordsMissedSideBySideAreHeardAgainInOneCut) {
    CutByCutRecognizer recognizer({"Eight lanterns.", "You carry the rope."});
    const stt::CheckResult result =
        stt::CheckAudio(recognizer, Silence(3.0), "Eight lanterns. You carry the rope.", TimesOfLanternsLine());
    EXPECT_TRUE(result.Ok());
    EXPECT_EQ(result.reheard.size(), 4u);
    ASSERT_EQ(recognizer.seconds.size(), 2u);
    EXPECT_NEAR(recognizer.seconds[1], 1.2 + 2 * 0.4, 0.01);
}

TEST(RehearTest, AWordItsStretchMissedTooIsHeardAlone) {
    CutByCutRecognizer recognizer({"Eight lanterns.", "You carry the.", "Rope."});
    const stt::CheckResult result =
        stt::CheckAudio(recognizer, Silence(3.0), "Eight lanterns. You carry the rope.", TimesOfLanternsLine());
    EXPECT_TRUE(result.Ok());
    ASSERT_EQ(result.reheard.size(), 4u);
    EXPECT_EQ(result.reheard[3].word, "rope.");
    EXPECT_EQ(result.reheard[3].heard, "Rope.");
}

TEST(RehearTest, AWordLeftOutOfTheSpeechStaysUnheard) {
    CutByCutRecognizer recognizer({"Eight lanterns.", "You the rope.", "you the"});
    const stt::CheckResult result =
        stt::CheckAudio(recognizer, Silence(3.0), "Eight lanterns. You carry the rope.", TimesOfLanternsLine());
    ASSERT_EQ(result.unheard.size(), 1u);
    EXPECT_EQ(result.unheard[0].word, "carry");
}

TEST(RehearTest, TheLimitCountsCutsNotWords) {
    CutByCutRecognizer recognizer({"Eight lanterns.", "You carry the."});
    stt::CheckOptions options = TimesOfLanternsLine();
    options.rehear_limit = 1;  // the stretch, and nothing left for "rope." alone
    const stt::CheckResult result =
        stt::CheckAudio(recognizer, Silence(3.0), "Eight lanterns. You carry the rope.", options);
    ASSERT_EQ(result.unheard.size(), 1u);
    EXPECT_EQ(result.unheard[0].word, "rope.");
}

TEST(RehearTest, SwitchedOffOrOverTheLimitNothingIsHeardAgain) {
    {
        ScriptedRecognizer recognizer(BelieveYou(), "Madam.");
        stt::CheckOptions options;
        options.rehear = false;
        EXPECT_FALSE(stt::CheckAudio(recognizer, Silence(3.0), "I entirely believe you, madam.", options).Ok());
        EXPECT_TRUE(recognizer.cuts().empty());
    }
    {
        ScriptedRecognizer recognizer(BelieveYou(), "Madam.");
        stt::CheckOptions options;
        options.rehear_limit = 0;
        EXPECT_FALSE(stt::CheckAudio(recognizer, Silence(3.0), "I entirely believe you, madam.", options).Ok());
        EXPECT_TRUE(recognizer.cuts().empty());
    }
}

// --- mishearings from JSON ---

TEST(MishearingsTest, FromJson) {
    const Mishearings m = Mishearings::FromJson(R"({
        "mishearings": [
            {"said": "whine", "heard": "wine", "note": "homophone"},
            {"said": "Nguyen go", "heard": "Wingo"},
            {"said": "moor-gate", "heard": "murgate"}
        ],
        "sounds_like": [{"word": "Xinhua", "as": "shinhwah"}]
    })");
    EXPECT_EQ(Unheard("a long whine, he said", "a long wine, he said", m), Words{});
    EXPECT_EQ(Unheard("letting Linh Nguyen go over", "letting Linh, Wingo over", m), Words{});
    EXPECT_EQ(Unheard("past the moor-gate at dusk", "past the Murgate at dusk", m), Words{});
    EXPECT_EQ(Unheard("News. Xinhua reported that", "News, Shinwah reported that", m), Words{});
    EXPECT_THROW(Mishearings::FromJson("[1, 2]"), std::runtime_error);
    EXPECT_THROW(Mishearings::FromJson("{\"mishearings\": [{\"said\": \"x\"}]}"), std::runtime_error);
    EXPECT_THROW(Mishearings::FromJson("not json"), std::runtime_error);
}

TEST(CheckResultTest, Json) {
    const std::string json = stt::ToJson(CheckText("The doctor saw the marks.", "The dog saw the marks."));
    EXPECT_NE(json.find("\"ok\": false"), std::string::npos) << json;
    EXPECT_NE(json.find("\"word\": \"doctor\""), std::string::npos) << json;
    EXPECT_NE(json.find("\"index\": 1"), std::string::npos) << json;
}

}  // namespace
