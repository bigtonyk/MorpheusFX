// The version three places state before a tag makes them one: both project() lines, the
// committed golden beside them in Tests/, and the version of the bundle this build made. On
// Windows that is the PE FileVersion of the module inside the .vst3; on a Mac it is
// CFBundleShortVersionString in the bundle's Info.plist. v0.2.0 came close to shipping a
// download whose resource still said 0.1.0 - an incremental build had reused the generated
// .rc - and no check read the binary back to notice. This one refuses to guess: it prints all
// four readings and fails unless they agree.
//
// It takes a bundle path the way the host checks do, so the same binary answers the same
// question in Debug on every push and in Release for the tag that ships.

#include <juce_core/juce_core.h>

#include <cstdio>
#include <optional>

namespace {

/// The version a project() line declares: the token after VERSION on the line that opens the
/// project, so a comment or a second VERSION word in the same file cannot be read as it.
std::optional<juce::String> projectVersion(const juce::File& cmakeLists, juce::String& error)
{
    if (!cmakeLists.existsAsFile())
    {
        error = "cannot read " + cmakeLists.getFullPathName();
        return {};
    }

    for (const auto& line : juce::StringArray::fromLines(cmakeLists.loadFileAsString()))
    {
        const juce::String trimmed = line.trim();
        if (!trimmed.startsWith("project("))
        {
            continue;
        }

        const juce::StringArray tokens = juce::StringArray::fromTokens(trimmed, " \t()", "");
        const int at = tokens.indexOf("VERSION");
        if (at >= 0 && at + 1 < tokens.size())
        {
            return tokens[at + 1];
        }
    }

    error = "no project(<name> VERSION <number>) line in " + cmakeLists.getFullPathName();
    return {};
}

/// The golden's one value: the first line that is neither blank nor a comment. Anything else
/// in the file is a note, as in the other goldens.
std::optional<juce::String> goldenVersion(const juce::File& file, juce::String& error)
{
    if (!file.existsAsFile())
    {
        error = "cannot read " + file.getFullPathName();
        return {};
    }

    for (const auto& line : juce::StringArray::fromLines(file.loadFileAsString()))
    {
        const juce::String trimmed = line.trim();
        if (!trimmed.isEmpty() && !trimmed.startsWithChar('#'))
        {
            return trimmed;
        }
    }

    error = "the golden holds no version: " + file.getFullPathName();
    return {};
}

/// The same version, however many parts each side states. The Windows resource holds four
/// parts and reads back as "0.2.0.0" through juce::File::getVersion(), where the project and
/// the tag state three; a missing part is a zero, so the two forms are one number and not a
/// mismatch to be explained away by a string compare.
bool sameVersion(const juce::String& a, const juce::String& b)
{
    const juce::StringArray left = juce::StringArray::fromTokens(a, ".", "");
    const juce::StringArray right = juce::StringArray::fromTokens(b, ".", "");
    const int parts = juce::jmax(left.size(), right.size());
    if (parts == 0)
    {
        return false;
    }

    for (int i = 0; i < parts; ++i)
    {
        const int one = i < left.size() ? left[i].getIntValue() : 0;
        const int other = i < right.size() ? right[i].getIntValue() : 0;
        if (one != other)
        {
            return false;
        }
    }
    return true;
}

#if ! JUCE_MAC
/// The file inside the bundle that carries the version resource. The bundle directory shares
/// the binary's name, and findFiles returns files only, so the directory itself is not it. A
/// Mac bundle has no such file: its version is the plist's.
juce::File binaryIn(const juce::File& bundle)
{
    juce::Array<juce::File> found;
    bundle.findChildFiles(found, juce::File::findFiles, true, "*.vst3");
    return found.isEmpty() ? juce::File() : found.getFirst();
}
#endif

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: MorphFXVersionCheck <path to MorphFX.vst3> [release tag]\n");
        return 2;
    }

    int failures = 0;
    const auto check = [&failures](bool condition, const juce::String& what) {
        std::printf("[%s] %s\n", condition ? "PASS" : "FAIL", what.toRawUTF8());
        if (!condition)
        {
            ++failures;
        }
    };

    const juce::File bundle{juce::String::fromUTF8(argv[1])};
    juce::String error;

    const auto golden = goldenVersion(juce::File{MORPHFX_VERSION_FILE}, error);
    const auto root = projectVersion(juce::File{MORPHFX_ROOT_CMAKE_FILE}, error);
    const auto adapter = projectVersion(juce::File{MORPHFX_ADAPTER_CMAKE_FILE}, error);

#if JUCE_MAC
    // A Mac bundle states its version in Contents/Info.plist, and juce::File reads that from
    // the bundle directory itself. The executable inside carries no version of its own, so it
    // is named here only to prove the bundle holds one.
    const juce::File binary = bundle.getChildFile("Contents/MacOS/MorphFX");
    const juce::String binaryVersion =
        bundle.isDirectory() ? bundle.getVersion() : juce::String();
#else
    const juce::File binary = binaryIn(bundle);
    const juce::String binaryVersion =
        binary.existsAsFile() ? binary.getVersion() : juce::String();
#endif

    // A tag is the fourth statement of the same number, and the one a release is filed under:
    // v0.2.0 says what the download must report, so it is compared rather than trusted to
    // have been typed correctly. checks.yml names no tag, and then this reading is skipped.
    const juce::String tag{juce::String::fromUTF8(argc >= 3 ? argv[2] : "")};
    const juce::String tagVersion = tag.startsWithChar('v') ? tag.substring(1) : tag;

    // Every reading is printed, so a mismatch is triaged from the log alone: which of the
    // four moved says whether the tag, the sheet, an incremental build or the checkout is at
    // fault.
    std::printf("golden:  %s (Tests/BundleVersion.txt)\n",
                golden.has_value() ? golden->toRawUTF8() : "(unreadable)");
    std::printf("root:    %s (CMakeLists.txt)\n",
                root.has_value() ? root->toRawUTF8() : "(unreadable)");
    std::printf("adapter: %s (adapter/CMakeLists.txt)\n",
                adapter.has_value() ? adapter->toRawUTF8() : "(unreadable)");
    std::printf("bundle:  %s (%s)\n",
                binary.existsAsFile() ? binaryVersion.toRawUTF8() : "(no binary found)",
                binary.existsAsFile() ? binary.getFileName().toRawUTF8()
                                      : bundle.getFullPathName().toRawUTF8());
    std::printf("tag:     %s\n", tag.isEmpty() ? "(not named)" : tag.toRawUTF8());
    if (!error.isEmpty())
    {
        std::printf("read:    %s\n", error.toRawUTF8());
    }

    check(golden.has_value(), "the committed version reads");
    const juce::String wanted = golden.value_or(juce::String());
    check(root.has_value(), "the core project version reads");
    check(adapter.has_value(), "the adapter project version reads");
    check(binary.existsAsFile(), "the bundle holds a binary to read");

    check(root.has_value() && sameVersion(*root, wanted),
          "the core project declares " + root.value_or("(unreadable)") + ", the committed " +
              wanted);
    check(adapter.has_value() && sameVersion(*adapter, wanted),
          "the adapter project declares " + adapter.value_or("(unreadable)") +
              ", the committed " + wanted);
    check(binary.existsAsFile() && sameVersion(binaryVersion, wanted),
          "the bundle's version is " +
              (binaryVersion.isEmpty() ? juce::String("(none)") : binaryVersion) +
              ", the committed " + wanted);

    if (tagVersion.isEmpty())
    {
        std::printf("[SKIP] no release tag named, so there is no release name to read\n");
    }
    else
    {
        check(sameVersion(tagVersion, wanted),
              "the release tag names " + tagVersion + ", the committed " + wanted);
    }

    const bool agreed = failures == 0;
    const bool projectsAgree = root.has_value() && adapter.has_value() &&
                               sameVersion(*root, wanted) && sameVersion(*adapter, wanted);
    const char* const tagState =
        tagVersion.isEmpty() ? "skipped" : (sameVersion(tagVersion, wanted) ? "ok" : "FAILED");
    std::printf("RESULT golden=%s projects=%s bundle=%s tag=%s\n",
                golden.has_value() ? "ok" : "FAILED", projectsAgree ? "ok" : "FAILED",
                binary.existsAsFile() && sameVersion(binaryVersion, wanted) ? "ok" : "FAILED",
                tagState);
    return agreed ? 0 : 1;
}
