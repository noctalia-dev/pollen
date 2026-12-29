<script lang="ts">
  const lead = 'Pollen doesn’t track you. The desktop has no telemetry, and we don’t keep access logs on our server.';
</script>

<svelte:head>
  <title>Privacy | Pollen</title>
  <meta name="description" content={lead} />
  <meta property="og:title" content="Privacy | Pollen" />
  <meta property="og:description" content={lead} />
  <meta property="og:type" content="article" />
</svelte:head>

<main id="main" class="container info-page">
  <header class="page-intro">
    <div>
      <h1>Privacy</h1>
      <p>{lead}</p>
    </div>
  </header>
  <div class="prose">
    <p>Some features still need the internet: a forecast has to come from somewhere. Here is what they send, and who gets it. As with any connection, the other side also sees your IP address.</p>

    <h2>Weather and location</h2>
    <p>Type in a city and our server looks up its coordinates. Turn on <strong>Auto-locate</strong> and our server estimates them from your IP address instead.</p>
    <p>Your desktop then sends the coordinates to <a href="https://open-meteo.com/" target="_blank" rel="noreferrer">Open-Meteo</a>, which provides the forecast. You can <a href="/docs/weather/">turn the forecast off</a>.</p>

    <h2>Calendars</h2>
    <p>Your events never pass through our server. Your desktop gets them straight from Google, iCloud or whichever calendar you add.</p>
    <p>Google Calendar needs our help with one step: signing in and staying signed in. Our server passes the sign-in tokens between Google and your desktop. <a href="/docs/calendar/">Other calendars</a> don’t involve us at all.</p>

    <h2>Everything else</h2>
    <ul>
      <li><strong>Themes:</strong> community palettes and templates come from our server.</li>
      <li><strong>Album covers:</strong> these come from the address your media player provides, or from YouTube if you’re playing a YouTube video.</li>
      <li><strong>Currency conversion:</strong> the launcher downloads public exchange rates and does the math on your computer.</li>
      <li><strong>Public IP address:</strong> if you choose to show it, our server tells your desktop what it is. This is off by default.</li>
      <li><strong>Plugins:</strong> these come from GitHub, or from other sources you add. A plugin can also go online by itself, so install ones you trust.</li>
    </ul>

    <h2>Going offline</h2>
    <p>Turn on <strong>Offline mode</strong> under <strong>Settings → Power &amp; Security → Privacy &amp; Permissions</strong> to stop weather, online calendars, themes, album covers and exchange rates from connecting. Automatic plugin updates have their own switch in <a href="/docs/plugins/">Settings → Plugins</a>.</p>
    <p>Clipboard and notification history stay on your computer. You can <a href="/docs/privacy/">choose what to keep</a>.</p>
  </div>
</main>
