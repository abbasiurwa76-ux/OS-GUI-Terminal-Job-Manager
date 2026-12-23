# Owner: Farooq, 242751
# Use independent commands; scheduling may reorder lines.
sleep 1
printf "Linux\nUbuntu\nLinux\n" | grep Linux | wc -l
sleep 0.4
echo Batch demo complete
