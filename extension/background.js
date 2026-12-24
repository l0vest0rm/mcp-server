import {templates} from './api.js';

// Only the extension context contacts loopback; page scripts never supply URLs.
chrome.runtime.onMessage.addListener((message, sender, reply) => {
  if (sender.id !== chrome.runtime.id || message.action !== 'promptTemplates') return;
  templates(message.save).then(items => reply({items}), error => reply({error: error.message}));
  return true;
});
