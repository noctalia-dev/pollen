<script lang="ts">
  const lead = 'We’re a small team building a Linux desktop in our spare time. We want you to feel at home in Pollen.';
</script>

<svelte:head>
  <title>Our ethos | Pollen</title>
  <meta name="description" content={lead} />
  <meta property="og:title" content="Our ethos | Pollen" />
  <meta property="og:description" content={lead} />
  <meta property="og:type" content="article" />
</svelte:head>

<main id="main" class="container info-page">
  <header class="page-intro">
    <div>
      <h1>Our ethos</h1>
      <p>{lead}</p>
    </div>
  </header>
  <div class="prose">
    <h2>What you can expect</h2>
    <p>You should be able to find your way around Pollen without reading a manual. That’s why windows open in a familiar stack and the settings you’re most likely to need come first. Prefer tiling? Switch it on. Rather edit a text file than click through Settings? You can do that too.</p>
    <p>Tell us when something gets in your way. We’ll consider how a change would fit the desktop as a whole and be honest about what we can maintain. Sometimes that means saying no, even to a good idea.</p>

    <h2>Working together</h2>
    <p>We give the project the time we have. We can’t promise a reply by a particular date, that a contribution will be merged, or when a feature will ship. If something seems to have slipped through the cracks, one friendly reminder is welcome.</p>
    <p>Disagree with a decision? Tell us what you’d do differently and why. Treat the people on the other side of the conversation with respect. Repeated demands and harassment aren’t welcome here.</p>

    <h2>How to help</h2>
    <p>A bug report with steps we can follow, a clearer explanation in a guide, a translation or a test on hardware we don’t have can make a real difference.</p>
    <p>Before writing code, start or join a discussion about the problem so we can agree on the scope. Keep the change focused and explain why it helps.</p>
    <p>You don’t owe us a contribution. If all you want to do is use Pollen, we’re glad you’re here.</p>
  </div>
</main>
