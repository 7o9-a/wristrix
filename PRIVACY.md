# Privacy

Wristrix has no central server. The people who make it receive nothing: no messages, no accounts, no statistics.

**The bridge you choose** does the work. It signs in to your Matrix account, decrypts your messages and stores them, so that the
watch can show them. Whoever runs it can read them, so only use a bridge run by yourself or by somebody you trust. That person
is also the one to ask about your data.

**The watch and the phone** keep what they need: the address of your bridge, a key to sign in there, your settings, and on the
watch the names and last messages of your recent chats.

**On the way** between your phone and the bridge, everything is encrypted (https). Only a bridge in your own home network may be
reached without it.

**Others involved:**
- Your Matrix homeserver stores your messages, as with every Matrix app. Encrypted ones stay encrypted there.
- What you speak is turned into text by the speech recognition set up in the Pebble app.
- If you switch on notifications on the bridge's web page, they travel encrypted through the push service of your phone or
  browser.

**Deleting:** tap **Disconnect and delete everything** on the bridge's web page. That removes your account and messages from the
bridge. Removing the app from
the watch removes what is stored there.
