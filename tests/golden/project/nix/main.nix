let
  u = import ./u.nix;
in
{
  area = n: u.twice n + inner + dup n;
  shadow = twice: twice + 1;
}
