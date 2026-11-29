"""Freeze untouched pinned script-language controls on an owned private desktop."""

from script_language_capture import capture_language_reference

fixtures = [
    (
        "complete.rb",
        "# comment 界\nmodule Sample\n  class Item\n    def run(name)\n"
        "      @value = %Q{hello #{name}}\n      words = %w(one two)\n"
        "      expr = %r{a+b}i\n      symbol = %s(value)\n      raw = %q{raw}\n"
        "      text = <<~TEXT\nhello #{name} 界\nTEXT\n    end\n  end\nend\n"
        "=begin\ndoc 界\n=end\n__END__\ndata\n",
        "%Q",
    ),
    ("incomplete.rb", "module Sample\n  def run\n    text = <<TEXT\nunfinished 界 #{name\n", "<<"),
    (
        "complete.pl",
        '# comment 界\npackage Sample;\nsub run {\n  my $value = "hello $name";\n'
        "  my @items = qw(one two);\n  my %map = (one => 1);\n"
        "  $value =~ s/a+/b/g;\n  if ($value =~ m{foo}i) { print $value; }\n"
        '  my $text = <<"TEXT";\nhello $value 界\nTEXT\n}\n'
        "=pod\ndoc 界\n=cut\n__DATA__\ndata\n",
        "s/a+",
    ),
    ("incomplete.pm", "sub run {\n  my $text = <<TEXT;\nunfinished $name 界\n", "<<"),
    (
        "complete.tcl",
        "# comment 界\nnamespace eval Sample {\n  proc run {name} {\n"
        '    set text "hello $name [string length $name] 界"\n'
        "    set raw {braces {nested}}\n    set value ${name}\n"
        "    puts $text " + chr(92) + "\n      continued\n  }\n}\n",
        "[string",
    ),
    ("incomplete.tm", 'proc run {name} {\n  set text "unfinished $name [string length\n界\n', '"unfinished'),
]
completions = [
    ("Ruby Script", "rb", "requ", 0),
    ("Ruby Script", "rb", "$LOAD", 0),
    ("Ruby Script", "rb", "req", ord("u")),
    ("Ruby Script", "rb", "defined", 0),
    ("Perl Script", "pl", "prin", 0),
    ("Perl Script", "pl", "$FORM", 0),
    ("Perl Script", "pl", "@ARG", 0),
    ("Perl Script", "pl", "pri", ord("n")),
    ("Tcl Script", "tcl", "strin", 0),
    ("Tcl Script", "tcl", "tk_getO", 0),
    ("Tcl Script", "tcl", "stri", ord("n")),
]
characters = [
    ("Ruby Script", "rb", "value = ", ord("(")),
    ("Ruby Script", "rb", "value = ", ord('"')),
    ("Ruby Script", "rb", "value = 'raw\\", ord("'")),
    ("Ruby Script", "rb", "if ready", 13),
    ("Ruby Script", "rb", "while ready", 13),
    ("Ruby Script", "rb", "class Sample", 13),
    ("Ruby Script", "rb", "def run", 13),
    ("Perl Script", "pl", "sub run ", ord("{")),
    ("Perl Script", "pl", "$value = ", ord('"')),
    ("Perl Script", "pl", "$value = 'raw\\", ord("'")),
    ("Perl Script", "pl", "sub run {", 13),
    ("Tcl Script", "tcl", "proc run {} ", ord("{")),
    ("Tcl Script", "tcl", "set value ", ord('"')),
    ("Tcl Script", "tcl", "proc run {} {", 13),
    ("Tcl Script", "tcl", "  puts value " + chr(92), 13),
]

if __name__ == "__main__":
    capture_language_reference(
        __file__,
        fixtures,
        completions,
        characters,
        [("Ruby Script", "rb"), ("Perl Script", "pl"), ("Tcl Script", "tcl")],
        desktop_name="wxnotepad-original-dynamic-281",
        style_reference="dynamic_languages_reference.tsv",
        operations_reference="dynamic_operations_reference.tsv",
        include_line_states=True,
    )
