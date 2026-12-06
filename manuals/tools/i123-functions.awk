# The compiler's token inventory includes file operators and control tokens.
# Print only spellings that users can call as @functions.
BEGIN { FS = "[\",]+" }
$2 ~ /^@[A-Z@][A-Z0-9]*$/ && $3 ~ /WKF_K_(FIXED|COUNTED)/ {
    count = $4 + 0
    print $2, count (($3 ~ /WKF_K_COUNTED/) ? "+" : "")
}
