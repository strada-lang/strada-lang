#!/usr/bin/perl
# client.strada with Perl's own Net::FTP: made client.expected, and shows
# that the server of this test is a proper one.
#
#   client.pl PORT WORKDIR MODE PASSIVE CA
use strict;
use warnings;
use Net::FTP;

my $ftp;
sub say { print @_, "\n" }
sub slurp { open(my $f, "<:raw", $_[0]) or return "?"; local $/; my $x = <$f>; return defined $x ? $x : ""; }
sub spew { open(my $f, ">:raw", $_[0]) or die; print $f $_[1]; close($f); }
sub same { return slurp($_[0]) eq slurp($_[1]) ? "same" : "DIFFERENT"; }
sub names { my ($what, $l) = @_; say($what . ": " . (defined($l) ? join(" ", sort @$l) : "undef")); }

sub show {
    my ($what, $v) = @_;
    my $m = $ftp->message();
    $m =~ s/\n/|/g;
    $m =~ s/\d{14}/TIME/;
    say($what . ": " . ($v ? $v : "no") . " " . $ftp->code() . " " . $m);
}

sub main { my @argv = ("", @ARGV);
    my $mode = $argv[3];
    my %o = (Port => $argv[1], Timeout => 20, Passive => $argv[4]);
    if ($mode eq "implicit") { $o{"SSL"} = 1; }
    if ($mode eq "tls" || $mode eq "implicit") { $o{"SSL_ca_file"} = $argv[5]; }
    $ftp = Net::FTP->new($mode eq "v6" ? "::1" : ($mode eq "plain" ? "127.0.0.1" : "localhost"), %o);
    if (!defined($ftp)) { die("new: " . $@ . "\n"); }
    if ($mode eq "tls") { $ftp->starttls() or die("starttls: " . $ftp->message . "\n"); }
    chdir($argv[2]);

    show("wrong password", scalar($ftp->login("user", "wrong")));
    show("login", scalar($ftp->login("user", "secret")));
    if ($mode eq "implicit") { $ftp->prot("P"); }
    show("pwd", scalar($ftp->pwd()));

    show("mkdir", scalar($ftp->mkdir("a")));
    show("again", scalar($ftp->mkdir("a")));
    show("deep", scalar($ftp->mkdir("a/b/c d/e", 1)));
    show("quote", scalar($ftp->mkdir("q\"q")));
    show("cwd", scalar($ftp->cwd("q\"q")));
    show("pwd", scalar($ftp->pwd()));
    show("cdup", scalar($ftp->cdup()));
    show("no dir", scalar($ftp->cwd("nowhere")));

    show("binary", scalar($ftp->binary()));
    show("put", scalar($ftp->put("big")));
    show("size", scalar($ftp->size("big")));
    show("get", scalar($ftp->get("big", "got")));
    say(same("big", "got"));
    show("no file", scalar($ftp->get("nothing", "nogot")));
    say(-e "nogot" ? "made a file" : "no local file");
    show("append", scalar($ftp->append("text", "big")));
    show("size", scalar($ftp->size("big")));
    show("from", scalar($ftp->get("big", "tail", 300000)));
    say(same("text", "tail"));
    spew("got", substr(slurp("big"), 0, 1000));
    $ftp->restart(1000);
    show("restart", scalar($ftp->get("big", "got")));
    say(-s "got");
    open(my $fh, "<:raw", "big") or die;
    seek($fh, 299990, 0);
    $ftp->restart(299990);
    show("the rest of a handle", scalar($ftp->put($fh, "big")));
    close($fh);
    open($fh, ">:raw", "got") or die;
    $ftp->hash(\*STDOUT, 50000);
    show("into a handle", $ftp->get("big", $fh) ? 1 : 0);
    close($fh);
    $ftp->hash(undef);
    say(same("big", "got"));
    show("put empty", scalar($ftp->put("empty", "a/b/nil")));
    show("get empty", scalar($ftp->get("a/b/nil")));
    say(-s("nil") || 0);

    show("ascii", scalar($ftp->ascii()));
    show("put", scalar($ftp->put("text")));
    show("put", scalar($ftp->put("mixed")));
    show("get", scalar($ftp->get("mixed", "mixed.a")));
    show("binary", scalar($ftp->type("I")));
    show("raw", scalar($ftp->get("text", "text.raw")));
    show("raw", scalar($ftp->get("mixed", "mixed.raw")));

    show("mdtm", scalar($ftp->mdtm("text") > 1700000000));
    my $l = $ftp->ls();
    names("ls", $l);
    $l = $ftp->ls("a/b");
    names("ls", $l);
    $l = $ftp->ls("nowhere");
    names("ls", $l);
    my @l = $ftp->dir("a");
    say(scalar(@l) . " " . $l[0]);
    show("rename", scalar($ftp->rename("text", "a/moved")));
    show("rename", scalar($ftp->rename("text", "x")));
    show("delete", scalar($ftp->delete("mixed")));
    show("delete", scalar($ftp->delete("mixed")));
    my $u = $ftp->put_unique("text");
    say("unique " . $u);
    show("delete", scalar($ftp->delete($u)));

    my $d = $ftp->stor("s");
    say($d->write("hello", 5) + $d->write("world", 3));
    show("stored", scalar($d->close()));
    show("size", scalar($ftp->size("s")));
    $d = $ftp->retr("s");
    my $buf = "";
    while (my $n = $d->read($buf, 3)) { print($n . "=" . $buf . " "); }
    say($d->bytes_read());
    show("read", scalar($d->close()));
    show("cut", scalar($ftp->get("cut", "cut.got")));

    show("not empty", scalar($ftp->rmdir("a")));
    show("rmdir", scalar($ftp->rmdir("a", 1)));
    $l = $ftp->ls();
    names("ls", $l);
    show("syst", scalar($ftp->quot("syst")));
    show("unknown", scalar($ftp->quot("xyzzy", "a", "b")));
    say(join("|", $ftp->feature("MLST")) . " " . $ftp->supported("SIZE") . $ftp->supported("DELE") . ($ftp->supported("ALLO") || 0));
    show("quit", scalar($ftp->quit()));
    return 0;
}

exit(main());
