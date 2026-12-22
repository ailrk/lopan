twice() { echo $(( $1 * 2 )); }
outer() {
  inner() { echo "$1"; }
  inner "$1"
}
