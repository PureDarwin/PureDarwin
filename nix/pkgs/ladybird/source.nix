# copyright (c) 2026 the puredarwin project, spdx-license-identifier: mpl-2.0 or bsd-2-clause
# pinned upstream ladybird source shared by overlay ports and the browser build
{ fetchFromGitHub }:

fetchFromGitHub {
  owner = "LadybirdBrowser";
  repo = "ladybird";
  rev = "518b352670609c9cc62315ebae7a6cf778f9aadb";
  sha256 = "130f2j2fj3pylpc3n0rx8rsbi9ij6dmv2s2h02fy2m6iski6vwjl";
}
