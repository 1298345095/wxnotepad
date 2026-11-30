#pragma once

#include <cstdint>

class EditorControl;
enum class SyntaxLanguage : uint8_t;

enum class CommentCommand { Line, Block };
enum class AsmLineCommentChar { Semicolon = 0, Sharp = 1, Slash = 2, At = 3 };

struct CommentOptions {
    bool spaceAfterComment;
    AsmLineCommentChar asmLineCommentChar;
};

bool CanToggleComments(SyntaxLanguage language, CommentCommand command);
// Read the live selection/style context and apply the original marker and
// line/block fallback rules. False reports an unsupported rectangular selection.
bool ToggleComments(EditorControl& editor, SyntaxLanguage language, CommentCommand command,
                    const CommentOptions& options);
